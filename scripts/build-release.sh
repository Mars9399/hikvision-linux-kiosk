#!/bin/sh
set -eu

VERSION=1.0.3
PACKAGE=guiyi-hikvision-kiosk
SCRIPT_DIR=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)
PROJECT_DIR=$(CDPATH= cd -- "$SCRIPT_DIR/.." && pwd)
OUTPUT_DIR=${1:-"$PROJECT_DIR/dist"}
SDK_ROOT=${HIKVISION_SDK_ROOT:-/opt/hikvision/sdk}
SADP_ROOT=${HIKVISION_SADP_ROOT:-/opt/hikvision/sadp}

for command_name in cmake ninja dpkg-deb; do
    if ! command -v "$command_name" >/dev/null 2>&1; then
        printf 'Required command not found: %s\n' "$command_name" >&2
        exit 1
    fi
done
if [ ! -d "$SDK_ROOT" ] || [ ! -d "$SADP_ROOT" ]; then
    printf '%s\n' 'Install the official SDKs first or set HIKVISION_SDK_ROOT and HIKVISION_SADP_ROOT.' >&2
    exit 1
fi

ARCH=$(dpkg --print-architecture)
BUILD_DIR=$(mktemp -d /tmp/hikvision-kiosk-release-build.XXXXXX)
PACKAGE_ROOT=$(mktemp -d /tmp/hikvision-kiosk-package.XXXXXX)
cleanup() {
    rm -rf -- "$BUILD_DIR" "$PACKAGE_ROOT"
}
trap cleanup EXIT HUP INT TERM

cmake -S "$PROJECT_DIR" -B "$BUILD_DIR" -G Ninja \
    -DCMAKE_BUILD_TYPE=Release \
    -DHIKVISION_SDK_ROOT="$SDK_ROOT" \
    -DHIKVISION_SADP_ROOT="$SADP_ROOT"
cmake --build "$BUILD_DIR" --parallel

install -d "$PACKAGE_ROOT/DEBIAN" \
    "$PACKAGE_ROOT/usr/local/bin" \
    "$PACKAGE_ROOT/usr/local/libexec" \
    "$PACKAGE_ROOT/usr/local/sbin" \
    "$PACKAGE_ROOT/usr/local/share/hikvision-kiosk" \
    "$PACKAGE_ROOT/usr/local/share/hikvision-kiosk/stability" \
    "$PACKAGE_ROOT/usr/local/share/doc/hikvision-kiosk" \
    "$PACKAGE_ROOT/lib/systemd/system" \
    "$PACKAGE_ROOT/etc/sudoers.d" \
    "$PACKAGE_ROOT/etc/logrotate.d"

install -m 0755 "$BUILD_DIR/hikvision-kiosk" "$PACKAGE_ROOT/usr/local/bin/hikvision-kiosk"
strip "$PACKAGE_ROOT/usr/local/bin/hikvision-kiosk" 2>/dev/null || true
install -m 0755 "$PROJECT_DIR/deploy/hikvision-kiosk-session" "$PACKAGE_ROOT/usr/local/libexec/"
install -m 0755 "$PROJECT_DIR/deploy/hikvision-kiosk-launcher" "$PACKAGE_ROOT/usr/local/libexec/"
install -m 0755 "$PROJECT_DIR/deploy/hikvision-kiosk-power" "$PACKAGE_ROOT/usr/local/libexec/"
install -m 0755 "$PROJECT_DIR/scripts/install-vendor-sdk.sh" "$PACKAGE_ROOT/usr/local/sbin/hikvision-kiosk-install-sdk"
install -m 0755 "$PROJECT_DIR/scripts/enable-kiosk-boot.sh" "$PACKAGE_ROOT/usr/local/sbin/hikvision-kiosk-enable-boot"
install -m 0755 "$PROJECT_DIR/scripts/restore-desktop.sh" "$PACKAGE_ROOT/usr/local/sbin/hikvision-kiosk-restore-desktop"
install -m 0644 "$PROJECT_DIR/deploy/hikvision-kiosk.service" "$PACKAGE_ROOT/lib/systemd/system/"
install -m 0440 "$PROJECT_DIR/deploy/hikvision-kiosk.sudoers" "$PACKAGE_ROOT/etc/sudoers.d/hikvision-kiosk"
install -m 0644 "$PROJECT_DIR/deploy/hikvision-kiosk.logrotate" "$PACKAGE_ROOT/etc/logrotate.d/hikvision-kiosk"
install -m 0644 "$PROJECT_DIR/config/config.ini.example" "$PACKAGE_ROOT/usr/local/share/hikvision-kiosk/"
install -m 0644 "$PROJECT_DIR/deploy/fcitx5-profile" "$PACKAGE_ROOT/usr/local/share/hikvision-kiosk/"
install -m 0644 \
    "$PROJECT_DIR/deploy/runtime-software-decode.env" \
    "$PROJECT_DIR/deploy/50-hikvision-hardware-watchdog.conf" \
    "$PROJECT_DIR/deploy/hikvision-hardware-watchdog.service" \
    "$PROJECT_DIR/deploy/coretemp.conf" \
    "$PROJECT_DIR/deploy/sysstat" \
    "$PACKAGE_ROOT/usr/local/share/hikvision-kiosk/stability/"
install -m 0644 "$PROJECT_DIR/README.md" "$PROJECT_DIR/LICENSE" \
    "$PROJECT_DIR/THIRD_PARTY_NOTICES.md" "$PROJECT_DIR/CHANGELOG.md" \
    "$PACKAGE_ROOT/usr/local/share/doc/hikvision-kiosk/"
install -m 0644 "$PROJECT_DIR/docs/SSH_MANUAL_DEPLOYMENT.md" \
    "$PACKAGE_ROOT/usr/local/share/doc/hikvision-kiosk/SSH_MANUAL_DEPLOYMENT.md"

cat > "$PACKAGE_ROOT/DEBIAN/control" <<EOF
Package: $PACKAGE
Version: $VERSION
Section: video
Priority: optional
Architecture: $ARCH
Maintainer: Guiyi Technology
Depends: libc6, libstdc++6, libqt6core6t64 | libqt6core6, libqt6gui6, libqt6widgets6, libswscale7, fonts-noto-cjk, xinit, xserver-xorg-core, x11-xserver-utils, sudo, logrotate
Recommends: fcitx5, fcitx5-chinese-addons, fcitx5-frontend-qt6, smartmontools, lm-sensors, sysstat, atop
Description: Full-screen Hikvision NVR/DVR Linux kiosk client
 Preview, search, playback, export and PTZ client for a dedicated X11 kiosk.
 Vendor SDK files are not included and must be installed separately.
EOF

cat > "$PACKAGE_ROOT/DEBIAN/postinst" <<'EOF'
#!/bin/sh
set -e
if ! getent group hikvision-kiosk >/dev/null 2>&1; then
    groupadd --system hikvision-kiosk
fi
if ! id hikvision-kiosk >/dev/null 2>&1; then
    useradd --system --gid hikvision-kiosk --home-dir /var/lib/hikvision-kiosk \
        --create-home --shell /usr/sbin/nologin hikvision-kiosk
fi
for device_group in video render audio input; do
    if getent group "$device_group" >/dev/null 2>&1; then
        usermod -a -G "$device_group" hikvision-kiosk
    fi
done
install -d -o hikvision-kiosk -g hikvision-kiosk -m 0750 \
    /var/lib/hikvision-kiosk /var/lib/hikvision-kiosk/.config \
    /var/lib/hikvision-kiosk/.config/fcitx5 /var/log/hikvision-kiosk \
    /var/log/hikvision-kiosk/sdk
install -d -o root -g hikvision-kiosk -m 0750 /etc/hikvision-kiosk
if [ ! -f /etc/hikvision-kiosk/config.ini ]; then
    install -o root -g hikvision-kiosk -m 0640 \
        /usr/local/share/hikvision-kiosk/config.ini.example /etc/hikvision-kiosk/config.ini
fi
if [ ! -f /etc/hikvision-kiosk/secret.env ]; then
    printf '%s\n' 'HIKVISION_PASSWORD=' 'HIKVISION_VERIFICATION_CODE=' > /etc/hikvision-kiosk/secret.env
    chmod 0600 /etc/hikvision-kiosk/secret.env
fi
if [ ! -f /etc/hikvision-kiosk/runtime.env ]; then
    printf '%s\n' '# LIBGL_ALWAYS_SOFTWARE=1' > /etc/hikvision-kiosk/runtime.env
    chmod 0644 /etc/hikvision-kiosk/runtime.env
fi
if [ ! -f /var/lib/hikvision-kiosk/.config/fcitx5/profile ]; then
    install -o hikvision-kiosk -g hikvision-kiosk -m 0640 \
        /usr/local/share/hikvision-kiosk/fcitx5-profile \
        /var/lib/hikvision-kiosk/.config/fcitx5/profile
fi
visudo -cf /etc/sudoers.d/hikvision-kiosk >/dev/null
systemctl daemon-reload || true
printf '%s\n' \
  'Installed without enabling kiosk boot.' \
  'Next: install the separately downloaded Hikvision SDKs with' \
  '  sudo hikvision-kiosk-install-sdk --sdk-dir DIR --sadp-dir DIR' \
  'Then edit /etc/hikvision-kiosk/config.ini and run' \
  '  sudo hikvision-kiosk-enable-boot'
EOF

cat > "$PACKAGE_ROOT/DEBIAN/prerm" <<'EOF'
#!/bin/sh
set -e
if [ "${1:-}" = remove ]; then
    systemctl disable --now hikvision-kiosk.service >/dev/null 2>&1 || true
fi
EOF

cat > "$PACKAGE_ROOT/DEBIAN/postrm" <<'EOF'
#!/bin/sh
set -e
systemctl daemon-reload >/dev/null 2>&1 || true
EOF
chmod 0755 "$PACKAGE_ROOT/DEBIAN/postinst" "$PACKAGE_ROOT/DEBIAN/prerm" "$PACKAGE_ROOT/DEBIAN/postrm"

mkdir -p "$OUTPUT_DIR"
OUTPUT_FILE="$OUTPUT_DIR/${PACKAGE}_${VERSION}_${ARCH}.deb"
dpkg-deb --root-owner-group --build "$PACKAGE_ROOT" "$OUTPUT_FILE"
(cd "$OUTPUT_DIR" && sha256sum "$(basename "$OUTPUT_FILE")" > "$(basename "$OUTPUT_FILE").sha256")
printf 'Created %s\n' "$OUTPUT_FILE"
