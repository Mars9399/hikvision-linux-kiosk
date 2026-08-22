#!/bin/sh
set -eu

usage() {
    printf '%s\n' \
      'Usage: sudo hikvision-kiosk-install-sdk --sdk-dir DIR --sadp-dir DIR' \
      '' \
      'Installs separately licensed Hikvision Linux SDK files under /opt/hikvision.'
}

SDK_SOURCE=
SADP_SOURCE=
while [ "$#" -gt 0 ]; do
    case "$1" in
        --sdk-dir) SDK_SOURCE=${2:?missing SDK directory}; shift 2 ;;
        --sadp-dir) SADP_SOURCE=${2:?missing SADP SDK directory}; shift 2 ;;
        -h|--help) usage; exit 0 ;;
        *) printf 'Unknown argument: %s\n' "$1" >&2; usage >&2; exit 2 ;;
    esac
done

if [ "$(id -u)" -ne 0 ]; then
    printf '%s\n' 'Run as root (sudo).' >&2
    exit 1
fi
if [ -z "$SDK_SOURCE" ] || [ ! -d "$SDK_SOURCE" ]; then
    printf '%s\n' '--sdk-dir must point to an extracted official HCNetSDK directory.' >&2
    exit 1
fi
if [ -z "$SADP_SOURCE" ] || [ ! -d "$SADP_SOURCE" ]; then
    printf '%s\n' '--sadp-dir must point to an extracted official SADP directory.' >&2
    exit 1
fi

shortest_match() {
    find "$1" -name "$2" -type f -print |
        awk 'NR == 1 || length($0) < length(best) { best = $0 } END { print best }'
}

HC_HEADER=$(shortest_match "$SDK_SOURCE" HCNetSDK.h)
PLAY_HEADER=$(shortest_match "$SDK_SOURCE" LinuxPlayM4.h)
HC_LIBRARY=$(shortest_match "$SDK_SOURCE" libhcnetsdk.so)
PLAY_LIBRARY=$(shortest_match "$SDK_SOURCE" libPlayCtrl.so)
SADP_HEADER=$(shortest_match "$SADP_SOURCE" Sadp.h)
SADP_LIBRARY=$(shortest_match "$SADP_SOURCE" libSadp.so)
if [ -z "$SADP_LIBRARY" ]; then
    SADP_LIBRARY=$(shortest_match "$SADP_SOURCE" libsadp.so)
fi

if [ -z "$HC_HEADER" ] || [ -z "$PLAY_HEADER" ] ||
   [ -z "$HC_LIBRARY" ] || [ -z "$PLAY_LIBRARY" ]; then
    printf '%s\n' 'HCNetSDK package is incomplete.' >&2
    exit 1
fi
if [ -z "$SADP_HEADER" ] || [ -z "$SADP_LIBRARY" ]; then
    printf '%s\n' 'SADP package is incomplete.' >&2
    exit 1
fi

install -d -m 0755 /opt/hikvision/sdk/include /opt/hikvision/sdk/lib
cp -a "$(dirname -- "$HC_HEADER")"/. /opt/hikvision/sdk/include/
cp -a "$PLAY_HEADER" /opt/hikvision/sdk/include/LinuxPlayM4.h
cp -a "$(dirname -- "$HC_LIBRARY")"/. /opt/hikvision/sdk/lib/

install -d -m 0755 /opt/hikvision/sadp/include /opt/hikvision/sadp/lib
cp -a "$(dirname -- "$SADP_HEADER")"/. /opt/hikvision/sadp/include/
cp -a "$(dirname -- "$SADP_LIBRARY")"/. /opt/hikvision/sadp/lib/
chmod -R a+rX /opt/hikvision

printf '%s\n' \
  'Hikvision SDK files installed under /opt/hikvision.' \
  'They remain subject to the vendor license accepted when downloaded.'
