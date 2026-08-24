#!/bin/sh
set -eu

usage() {
    printf '%s\n' \
      'Usage: sudo sh ./scripts/install.sh --sdk-dir DIR --sadp-dir DIR [--config FILE] [--install-deps] [--enable-boot]' \
      '' \
      '  --sdk-dir DIR   Extracted official HCNetSDK Linux64/ArmLinux64 directory' \
      '  --sadp-dir DIR  Extracted official SADP SDK Linux64 directory' \
      '  --config FILE   Existing INI config to install (default: config/config.ini.example)' \
      '  --install-deps  Install build/X11/Qt packages with apt or dnf' \
      '  --enable-boot   Disable the display manager, use multi-user.target, and enable kiosk boot'
}

SCRIPT_DIR=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)
PROJECT_DIR=$(CDPATH= cd -- "$SCRIPT_DIR/.." && pwd)

SDK_SOURCE=
SADP_SOURCE=
CONFIG_SOURCE="$PROJECT_DIR/config/config.ini.example"
INSTALL_DEPS=0
ENABLE_BOOT=0

while [ "$#" -gt 0 ]; do
    case "$1" in
        --sdk-dir) SDK_SOURCE=${2:?missing SDK directory}; shift 2 ;;
        --sadp-dir) SADP_SOURCE=${2:?missing SADP SDK directory}; shift 2 ;;
        --config) CONFIG_SOURCE=${2:?missing config file}; shift 2 ;;
        --install-deps) INSTALL_DEPS=1; shift ;;
        --enable-boot) ENABLE_BOOT=1; shift ;;
        -h|--help) usage; exit 0 ;;
        *) printf 'Unknown argument: %s\n' "$1" >&2; usage >&2; exit 2 ;;
    esac
done

if [ "$(id -u)" -ne 0 ]; then
    printf '%s\n' 'Run this installer as root (sudo).' >&2
    exit 1
fi
if [ -z "$SDK_SOURCE" ] || [ ! -d "$SDK_SOURCE" ]; then
    printf '%s\n' '--sdk-dir must point to an extracted official HCNetSDK directory.' >&2
    exit 1
fi
if [ -z "$SADP_SOURCE" ] || [ ! -d "$SADP_SOURCE" ]; then
    printf '%s\n' '--sadp-dir must point to an extracted official SADP Linux64 SDK directory.' >&2
    exit 1
fi
if [ ! -f "$CONFIG_SOURCE" ]; then
    printf 'Config file not found: %s\n' "$CONFIG_SOURCE" >&2
    exit 1
fi
# Prefer the vendor's top-level header/library directories over nested demo copies.
HEADER_FILE=$(find "$SDK_SOURCE" -name HCNetSDK.h -print | awk 'NR == 1 || length($0) < length(best) { best = $0 } END { print best }')
LIBRARY_FILE=$(find "$SDK_SOURCE" -name libhcnetsdk.so -print | awk 'NR == 1 || length($0) < length(best) { best = $0 } END { print best }')
PLAYM4_HEADER_FILE=$(find "$SDK_SOURCE" -name LinuxPlayM4.h -print | awk 'NR == 1 || length($0) < length(best) { best = $0 } END { print best }')
if [ -z "$HEADER_FILE" ] || [ -z "$LIBRARY_FILE" ] || [ -z "$PLAYM4_HEADER_FILE" ]; then
    printf '%s\n' 'The SDK directory must contain HCNetSDK.h, LinuxPlayM4.h and libhcnetsdk.so.' >&2
    exit 1
fi
SADP_HEADER_FILE=$(find "$SADP_SOURCE" -name Sadp.h -print | awk 'NR == 1 || length($0) < length(best) { best = $0 } END { print best }')
SADP_LIBRARY_FILE=$(find "$SADP_SOURCE" \( -name libSadp.so -o -name libsadp.so \) -print | awk 'NR == 1 || length($0) < length(best) { best = $0 } END { print best }')
if [ -z "$SADP_HEADER_FILE" ] || [ -z "$SADP_LIBRARY_FILE" ]; then
    printf '%s\n' 'The SADP SDK directory must contain Sadp.h and libSadp.so/libsadp.so.' >&2
    exit 1
fi

if [ "$INSTALL_DEPS" -eq 1 ]; then
    if command -v apt-get >/dev/null 2>&1; then
        apt-get update
        DEBIAN_FRONTEND=noninteractive apt-get install -y \
            build-essential cmake ninja-build pkg-config qt6-base-dev libswscale-dev \
            xinit xserver-xorg x11-xserver-utils sudo \
            logrotate \
            ca-certificates fonts-noto-cjk \
            fcitx5 fcitx5-chinese-addons fcitx5-frontend-qt6
    elif command -v dnf >/dev/null 2>&1; then
        dnf install -y gcc-c++ cmake ninja-build pkgconf-pkg-config qt6-qtbase-devel \
            ffmpeg-free-devel xorg-x11-server-Xorg xorg-x11-xinit xset sudo logrotate
    else
        printf '%s\n' 'Unsupported package manager; install CMake, C++17, Qt6 Widgets, Xorg, xinit and xset manually.' >&2
        exit 1
    fi
fi

for command_name in cmake find xinit sudo visudo; do
    if ! command -v "$command_name" >/dev/null 2>&1; then
        printf 'Required command not found: %s\n' "$command_name" >&2
        exit 1
    fi
done

HEADER_DIR=$(dirname -- "$HEADER_FILE")
LIBRARY_DIR=$(dirname -- "$LIBRARY_FILE")
install -d -m 0755 /opt/hikvision/sdk/include /opt/hikvision/sdk/lib
cp -a "$HEADER_DIR"/. /opt/hikvision/sdk/include/
cp -a "$PLAYM4_HEADER_FILE" /opt/hikvision/sdk/include/LinuxPlayM4.h
cp -a "$LIBRARY_DIR"/. /opt/hikvision/sdk/lib/
chmod -R a+rX /opt/hikvision/sdk

SADP_HEADER_DIR=$(dirname -- "$SADP_HEADER_FILE")
SADP_LIBRARY_DIR=$(dirname -- "$SADP_LIBRARY_FILE")
install -d -m 0755 /opt/hikvision/sadp/include /opt/hikvision/sadp/lib
cp -a "$SADP_HEADER_DIR"/. /opt/hikvision/sadp/include/
cp -a "$SADP_LIBRARY_DIR"/. /opt/hikvision/sadp/lib/
chmod -R a+rX /opt/hikvision/sadp

BUILD_DIR=$(mktemp -d /tmp/hikvision-kiosk-build.XXXXXX)
cleanup_build() {
    rm -rf -- "$BUILD_DIR"
}
trap cleanup_build EXIT HUP INT TERM
cmake -S "$PROJECT_DIR" -B "$BUILD_DIR" -G Ninja \
    -DCMAKE_BUILD_TYPE=Release \
    -DHIKVISION_SDK_ROOT=/opt/hikvision/sdk \
    -DHIKVISION_SADP_ROOT=/opt/hikvision/sadp \
    -DCMAKE_INSTALL_PREFIX=/usr/local
cmake --build "$BUILD_DIR" --parallel
cmake --install "$BUILD_DIR"

if ! getent group hikvision-kiosk >/dev/null 2>&1; then
    groupadd --system hikvision-kiosk
fi
if ! id hikvision-kiosk >/dev/null 2>&1; then
    useradd --system --gid hikvision-kiosk \
        --home-dir /var/lib/hikvision-kiosk --create-home --shell /usr/sbin/nologin hikvision-kiosk
fi
for device_group in video render audio input; do
    if getent group "$device_group" >/dev/null 2>&1; then
        usermod -a -G "$device_group" hikvision-kiosk
    fi
done

install -d -o hikvision-kiosk -g hikvision-kiosk -m 0750 /var/lib/hikvision-kiosk
install -d -o hikvision-kiosk -g hikvision-kiosk -m 0750 /var/lib/hikvision-kiosk/.config
install -d -o hikvision-kiosk -g hikvision-kiosk -m 0750 /var/lib/hikvision-kiosk/.config/fcitx5
if [ ! -f /var/lib/hikvision-kiosk/.config/fcitx5/profile ]; then
    install -o hikvision-kiosk -g hikvision-kiosk -m 0640 \
        "$PROJECT_DIR/deploy/fcitx5-profile" /var/lib/hikvision-kiosk/.config/fcitx5/profile
fi
install -d -o hikvision-kiosk -g hikvision-kiosk -m 0750 /var/log/hikvision-kiosk
install -d -o hikvision-kiosk -g hikvision-kiosk -m 0750 /var/log/hikvision-kiosk/sdk
install -d -o root -g hikvision-kiosk -m 0750 /etc/hikvision-kiosk
install -d -o root -g root -m 0755 /etc/logrotate.d
install -o root -g hikvision-kiosk -m 0640 "$CONFIG_SOURCE" /etc/hikvision-kiosk/config.ini
install -d -m 0755 /usr/local/libexec /usr/local/share/doc/hikvision-kiosk \
    /usr/local/share/hikvision-kiosk/stability
install -m 0755 "$PROJECT_DIR/deploy/hikvision-kiosk-session" /usr/local/libexec/hikvision-kiosk-session
install -m 0755 "$PROJECT_DIR/deploy/hikvision-kiosk-launcher" /usr/local/libexec/hikvision-kiosk-launcher
install -o root -g root -m 0755 "$PROJECT_DIR/deploy/hikvision-kiosk-power" /usr/local/libexec/hikvision-kiosk-power
install -m 0644 "$PROJECT_DIR/deploy/hikvision-kiosk.service" /etc/systemd/system/hikvision-kiosk.service
install -o root -g root -m 0440 "$PROJECT_DIR/deploy/hikvision-kiosk.sudoers" /etc/sudoers.d/hikvision-kiosk
install -o root -g root -m 0644 "$PROJECT_DIR/deploy/hikvision-kiosk.logrotate" /etc/logrotate.d/hikvision-kiosk
install -o root -g root -m 0644 \
    "$PROJECT_DIR/deploy/runtime-software-decode.env" \
    "$PROJECT_DIR/deploy/50-hikvision-hardware-watchdog.conf" \
    "$PROJECT_DIR/deploy/hikvision-hardware-watchdog.service" \
    "$PROJECT_DIR/deploy/coretemp.conf" \
    "$PROJECT_DIR/deploy/sysstat" \
    /usr/local/share/hikvision-kiosk/stability/
visudo -cf /etc/sudoers.d/hikvision-kiosk
install -m 0644 "$PROJECT_DIR/README.md" /usr/local/share/doc/hikvision-kiosk/README.md
install -m 0644 "$PROJECT_DIR/docs/SSH_MANUAL_DEPLOYMENT.md" \
    /usr/local/share/doc/hikvision-kiosk/SSH_MANUAL_DEPLOYMENT.md

if [ ! -f /etc/hikvision-kiosk/secret.env ]; then
    install -m 0600 /dev/null /etc/hikvision-kiosk/secret.env
    printf '%s\n' 'HIKVISION_PASSWORD=' 'HIKVISION_VERIFICATION_CODE=' > /etc/hikvision-kiosk/secret.env
fi
if [ ! -f /etc/hikvision-kiosk/runtime.env ]; then
    install -m 0644 /dev/null /etc/hikvision-kiosk/runtime.env
    printf '%s\n' \
      '# Uncomment only when the GPU/driver cannot render the Hikvision stream:' \
      '# LIBGL_ALWAYS_SOFTWARE=1' > /etc/hikvision-kiosk/runtime.env
fi

systemctl daemon-reload
if [ "$ENABLE_BOOT" -eq 1 ]; then
    sh "$PROJECT_DIR/scripts/enable-kiosk-boot.sh"
else
    printf '%s\n' \
      'Installed but not enabled at boot.' \
      'Edit /etc/hikvision-kiosk/config.ini and /etc/hikvision-kiosk/secret.env, then run:' \
      '  sudo sh ./scripts/enable-kiosk-boot.sh'
fi
