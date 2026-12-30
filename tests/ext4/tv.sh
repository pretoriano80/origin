#!/bin/bash
# the TV's side, in a namespace of its own (run.sh): ext4-drive.sh against a drive, a second one, and what 4.1.1 left
SRC=$1 W=$2 L1=$3 L2=$4
APP=io.github.betterstremio.origin
N1=$(stat -c '%Hr %Lr' "$L1") N2=$(stat -c '%Hr %Lr' "$L2")
mount --make-rprivate /
cp "$SRC" "$W/ext4-drive.sh"; SCRIPT=$W/ext4-drive.sh
mount -t tmpfs tmpfs /var; chmod 755 /var
rm -f /var/run; mkdir -p /var/run /var/palm/jail/$APP/tmp /var/lib/webosbrew/init.d
mkdir "$W/dev"; cp -a /dev/null /dev/zero "$W/dev/"; mount --bind "$W/dev" /dev
T=/var/palm/jail/$APP/tmp; mount -t tmpfs tmpfs $T
H=/var/lib/webosbrew MNT=$T/usb/sda/sda2 C=$T/usb/sda/sda2/$APP-cache
FAILS=0
ok() { if eval "$2"; then echo "ok   $1"; else echo "FAIL $1"; echo "$SAID"; FAILS=$((FAILS + 1)); fi; }
drive() { SAID=$(${SH:-/bin/sh} "$SCRIPT" "$@" 2>&1); ANS=$(echo "$SAID" | sed -n 's/^ORIGIN_EXT4=//p' | tail -1); }
app() { setpriv --reuid 5352 --regid 5000 --clear-groups sleep 1000 & A=$!; sleep 0.2; }
mounted() { grep -q " $MNT ext4 rw" /proc/mounts; }
old() {
  ln -s /media/developer/apps/usr/palm/applications/$APP/scripts/60-origin-usb $H/init.d/60-origin-usb
  ln -s /media/developer/apps/usr/palm/applications/$APP/scripts/65-origin-usb-mount $H/init.d/65-origin-usb-mount
  ln -sf /media/other/start.sh $H/init.d/90-other; echo x >$H/init.d/65-mine; echo x >$H/startup.sh
  echo log >$H/origin-usb-diagnostic.log; echo log >$H/origin-usb-mount.log
  (umask 077; printf I_APPROVE_EXTERNAL_USB_RW >$H/origin-usb-rw-enabled)
}
gone() { [ "$(ls -A $H | tr '\n' ' ')" = "init.d startup.sh " ] && [ "$(ls -A $H/init.d | tr '\n' ' ')" = "65-mine 90-other " ]; }

old; drive adopt
ok "an earlier version that was allowed: the answer says so, all stays until it is stored" '[ $ANS = allowed ] && [ -L $H/init.d/65-origin-usb-mount ]'
chmod 644 $H/origin-usb-rw-enabled; drive adopt
ok "a permission file others can read is none: all of it is removed, others' files are not" '[ $ANS = off ] && gone'
drive adopt; ok "nothing there" '[ $ANS = off ] && gone'

app; old; drive mount 5352 5000 $A
ok "no drive; what the earlier version left goes" '[ $ANS = none ] && gone'
mknod /dev/sda1 b $N2; mknod /dev/sda2 b $N1
drive mount 5352 5000 $A; ok "two EXT4 partitions: not guessed" '[ $ANS = many ] && ! mounted'
rm /dev/sda1
mkdir "$W/else"; mount /dev/sda2 "$W/else"; echo mine >"$W/else/film.mkv"; drive mount 5352 5000 $A
ok "mounted elsewhere already: left alone" '[ $ANS = elsewhere ] && ! mounted && [ ! -e "$W/else/$APP-cache" ]'
umount "$W/else"
drive mount 5352 5000 $A
ok "the drive is mounted, with the app's own folder" '[ $ANS = ok ] && mounted && [ "$(stat -c %u:%g:%a $C)" = 5352:5000:700 ]'
ok "not run, no devices, no root from it" 'grep " $MNT " /proc/mounts | grep nosuid | grep nodev | grep -q noexec'
drive mount 5352 5000 $A; ok "again: as it is" '[ $ANS = ok ] && [ $(grep -c " $MNT " /proc/mounts) = 1 ]'
sleep 4; ok "it stays while the app runs" mounted
ok "one guard" '[ $(pgrep -fc "ext4-drive.sh guard") = 1 ]'
setpriv --reuid 5352 --regid 5000 --clear-groups sh -c "echo a > $C/one; mkdir $C/debrid; echo b > $C/debrid/two; echo s > $C/origin-settings.json"
kill -9 $A; sleep 4.5
ok "the app is gone: unmounted, and no folder of ours in the app's place" '! mounted && [ ! -e $T/usb ] && [ ! -e /var/run/origin-ext4.app ]'
ok "no process of ours is left" '! pgrep -f "ext4-drive.sh guard" >/dev/null'

app; drive mount 5352 5000 $A; B=$A; ok "opened again: what was kept is there" '[ $ANS = ok ] && [ "$(cat $C/debrid/two)" = b ]'
kill -9 $B; app; drive mount 5352 5000 $A; sleep 4.5
ok "closed and opened at once: the old guard does not take the new app's drive" '[ $ANS = ok ] && mounted'
kill -9 $A; sleep 4.5

setpriv --reuid 6001 --regid 5000 --clear-groups sleep 1000 & A=$!; sleep 0.2; drive mount 6001 5000 $A
ok "installed again with another user id: the folder is the new one's" '[ $ANS = ok ] && [ "$(stat -c %u $C $C/debrid/two | sort -u)" = 6001 ]'
drive remove
ok "switched off: unmounted, the cache kept" '[ $ANS = off ] && ! mounted && [ ! -e $T/usb ]'
drive mount 6001 5000 $A; ok "switched on again" '[ $ANS = ok ] && [ -e $C/one ]'
exec 7<$C/one; drive remove cache; exec 7<&-
ok "switched off with the cache deleted, a film still open" '[ $ANS = off ] && ! mounted && [ ! -e $T/usb ]'
mount /dev/sda2 "$W/else"
ok "on the drive: the saved settings and the owner's own files stay, the cache is gone" '[ "$(ls -A "$W/else/$APP-cache")" = origin-settings.json ] && [ "$(cat "$W/else/film.mkv")" = mine ]'
umount "$W/else"

drive mount 6001 5000 $A; rm /dev/sda2; mknod /dev/sdb1 b $N2; drive mount 6001 5000 $A
ok "pulled out, and another plugged in: the first is let go" '[ $ANS = ok ] && ! mounted && grep -q " $T/usb/sdb/sdb1 ext4 rw" /proc/mounts'
drive remove; rm /dev/sdb1; mknod /dev/sda2 b $N1

mkdir -p $T/usb; ln -s /var/lib/webosbrew $T/usb/sda; drive mount 6001 5000 $A
ok "a link in the way is not followed" '[ $ANS = failed ] && gone'
rm -r "${T:?}/usb"
mount /dev/sda2 "$W/else"; rm -r "${W:?}/else/${APP:?}-cache"; ln -s / "$W/else/$APP-cache"; umount "$W/else"; drive mount 6001 5000 $A
ok "a link as the app's folder on the drive: refused" '[ $ANS = folder ] && ! mounted'
drive remove cache; ok "nor is anything deleted through it" '[ $ANS = off ] && [ -e /etc/passwd ]'
umount $T; drive mount 6001 5000 $A; ok "the app's folder is not set up yet" '[ $ANS = nojail ]'
drive mount '1;id' 0 1; ok "not a user id" '[ $ANS = usage ]'
cp "$SRC" /var/s.sh; chmod 644 /var/s.sh; SAID=$(setpriv --reuid 5352 --regid 5000 --clear-groups sh /var/s.sh remove 2>&1); ok "not as root" 'echo "$SAID" | grep -q ORIGIN_EXT4=noroot'
echo "fails: $FAILS"; [ $FAILS = 0 ]
