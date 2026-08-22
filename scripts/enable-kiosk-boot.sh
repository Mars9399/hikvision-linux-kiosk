#!/bin/sh
set -eu

if [ "$(id -u)" -ne 0 ]; then
    printf '%s\n' 'Run as root (sudo).' >&2
    exit 1
fi
if ! systemctl cat hikvision-kiosk.service >/dev/null 2>&1; then
    printf '%s\n' 'Install the project first with scripts/install.sh.' >&2
    exit 1
fi

STATE_DIR=/var/lib/hikvision-kiosk/install-state
install -d -o root -g root -m 0700 "$STATE_DIR"

if [ ! -f "$STATE_DIR/default-target" ]; then
    systemctl get-default > "$STATE_DIR/default-target"
fi
if systemctl list-unit-files display-manager.service >/dev/null 2>&1; then
    if systemctl is-enabled display-manager.service >/dev/null 2>&1; then
        printf '%s\n' enabled > "$STATE_DIR/display-manager-enabled"
    fi
    systemctl disable display-manager.service || true
fi

systemctl set-default multi-user.target
systemctl enable hikvision-kiosk.service

printf '%s\n' \
  'Kiosk boot is enabled. Reboot to enter the monitor UI directly.' \
  'To start now: systemctl start hikvision-kiosk.service' \
  'To restore the desktop: sudo hikvision-kiosk-restore-desktop (package install)' \
  'or sudo sh ./scripts/restore-desktop.sh (source install)'
