#!/bin/sh
set -eu

if [ "$(id -u)" -ne 0 ]; then
    printf '%s\n' 'Run as root (sudo).' >&2
    exit 1
fi

STATE_DIR=/var/lib/hikvision-kiosk/install-state
systemctl disable --now hikvision-kiosk.service || true

if [ -f "$STATE_DIR/default-target" ]; then
    SAVED_TARGET=$(sed -n '1p' "$STATE_DIR/default-target")
    case "$SAVED_TARGET" in
        graphical.target|multi-user.target) systemctl set-default "$SAVED_TARGET" ;;
        *) systemctl set-default graphical.target ;;
    esac
else
    systemctl set-default graphical.target
fi

if [ -f "$STATE_DIR/display-manager-enabled" ]; then
    systemctl enable display-manager.service
fi

printf '%s\n' 'Desktop boot restored. Reboot to apply it.'
