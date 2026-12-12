#!/bin/sh
# Register Origin's USB startup hooks. This script is invoked through HBC's root exec service.
# It never mounts a filesystem and never modifies system partitions.

# Mandatory eliminatory gate: nothing below this check runs without kernel EXT4 support.
if ! awk '$NF == "ext4" { found = 1 } END { exit(found ? 0 : 1) }' /proc/filesystems 2>/dev/null; then
    echo "EXT4 kernel support is unavailable; Origin USB hooks were not installed."
    exit 0
fi

[ "$(id -u 2>/dev/null)" = "0" ] || {
    echo "ERROR: registration helper did not run as root."
    exit 1
}

APP_ID=${1-}
case "$APP_ID" in
    io.github.betterstremio.origin) ;;
    *) echo "ERROR: unexpected Origin application ID."; exit 1 ;;
esac

APP_DIR="/media/developer/apps/usr/palm/applications/$APP_ID"
SCRIPT_DIR="$APP_DIR/scripts"
INIT_PARENT="/var/lib/webosbrew"
INIT_DIR="$INIT_PARENT/init.d"

for SCRIPT in 60-origin-usb 65-origin-usb-mount; do
    SOURCE="$SCRIPT_DIR/$SCRIPT"
    [ -f "$SOURCE" ] && [ ! -L "$SOURCE" ] && [ -x "$SOURCE" ] || {
        echo "ERROR: packaged startup script is missing, unsafe, or not executable: $SOURCE"
        exit 1
    }
done

# Do not follow symlinked Homebrew directories.
[ ! -L "$INIT_PARENT" ] || { echo "ERROR: $INIT_PARENT is a symlink; refusing registration."; exit 1; }
if [ -e "$INIT_PARENT" ]; then
    [ -d "$INIT_PARENT" ] || { echo "ERROR: $INIT_PARENT is not a directory."; exit 1; }
else
    mkdir "$INIT_PARENT" || { echo "ERROR: could not create $INIT_PARENT."; exit 1; }
fi
[ ! -L "$INIT_DIR" ] || { echo "ERROR: $INIT_DIR is a symlink; refusing registration."; exit 1; }
if [ -e "$INIT_DIR" ]; then
    [ -d "$INIT_DIR" ] || { echo "ERROR: $INIT_DIR is not a directory."; exit 1; }
else
    mkdir "$INIT_DIR" || { echo "ERROR: could not create $INIT_DIR."; exit 1; }
fi

register_hook() {
    NAME="$1"
    SOURCE="$SCRIPT_DIR/$NAME"
    DEST="$INIT_DIR/$NAME"
    if [ -L "$DEST" ]; then
        TARGET=$(readlink "$DEST" 2>/dev/null) || return 1
        [ "$TARGET" = "$SOURCE" ] || {
            echo "ERROR: existing hook symlink points elsewhere: $DEST -> $TARGET"
            return 1
        }
        echo "Already registered: $DEST"
        return 0
    fi
    if [ -e "$DEST" ]; then
        echo "ERROR: existing non-symlink hook will not be overwritten: $DEST"
        return 1
    fi
    ln -s "$SOURCE" "$DEST" || return 1
    echo "Registered: $DEST -> $SOURCE"
}

# Preflight both destinations so a conflict cannot leave a half-installed pair.
for NAME in 60-origin-usb 65-origin-usb-mount; do
    DEST="$INIT_DIR/$NAME"
    SOURCE="$SCRIPT_DIR/$NAME"
    if [ -L "$DEST" ]; then
        TARGET=$(readlink "$DEST" 2>/dev/null) || exit 1
        [ "$TARGET" = "$SOURCE" ] || {
            echo "ERROR: existing hook symlink points elsewhere: $DEST -> $TARGET"
            exit 1
        }
    elif [ -e "$DEST" ]; then
        echo "ERROR: existing non-symlink hook will not be overwritten: $DEST"
        exit 1
    fi
done

register_hook 60-origin-usb || exit 1
register_hook 65-origin-usb-mount || exit 1

echo "Origin USB startup hooks are registered."
echo "ORIGIN_USB_HOOKS_REGISTERED"
exit 0
