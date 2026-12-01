#!/usr/bin/env bash
# Collect evidence for unexpected full-machine reboots vs hikvision-kiosk
# service-only restarts. Safe to run on the kiosk host via:
#   ssh cctv@HOST 'sudo bash -s' < scripts/diagnose-reboot.sh
# or locally after copying the script.
set -u

HOST_LABEL="${1:-$(hostname -s 2>/dev/null || echo unknown)}"
STAMP="$(date -u +%Y%m%dT%H%M%SZ)"
OUT_DIR="${DIAG_OUT_DIR:-/tmp/hikvision-reboot-diag-${HOST_LABEL}-${STAMP}}"
mkdir -p "$OUT_DIR"

run() {
  local name="$1"
  shift
  {
    printf '+ %s\n' "$*"
    "$@" 2>&1 || true
    printf '\n'
  } >"$OUT_DIR/$name.txt"
}

section() {
  printf '\n===== %s =====\n' "$1"
}

have() { command -v "$1" >/dev/null 2>&1; }

sudo_wrap() {
  if [ "$(id -u)" -eq 0 ]; then
    "$@"
  elif have sudo; then
    sudo "$@"
  else
    "$@"
  fi
}

section "identity"
{
  date -Is
  hostnamectl 2>/dev/null || true
  uname -a
  cat /etc/os-release 2>/dev/null || true
  uptime
  who -b 2>/dev/null || true
} | tee "$OUT_DIR/00-identity.txt"

section "reboot-history"
{
  printf '--- last -x reboot shutdown ---\n'
  last -x reboot shutdown 2>/dev/null | head -60 || true
  printf '\n--- last reboot ---\n'
  last reboot 2>/dev/null | head -30 || true
  printf '\n--- journalctl --list-boots ---\n'
  sudo_wrap journalctl --list-boots 2>/dev/null | head -25 || true
} | tee "$OUT_DIR/01-reboot-history.txt"

section "previous-boot-tail"
{
  printf '--- previous boot last 200 lines ---\n'
  sudo_wrap journalctl -b -1 -n 200 --no-pager 2>/dev/null || \
    printf 'no previous boot journal (-b -1)\n'
} | tee "$OUT_DIR/02-prev-boot-tail.txt"

section "previous-boot-errors"
{
  sudo_wrap journalctl -b -1 -p err..alert --no-pager 2>/dev/null | tail -200 || true
} | tee "$OUT_DIR/03-prev-boot-errors.txt"

section "reboot-smoking-guns"
{
  sudo_wrap journalctl -b -1 --no-pager 2>/dev/null | \
    grep -Ei 'Watchdog|hardware watchdog|RuntimeWatchdog|Rebooting|Kernel panic|Out of memory|oom-kill|thermal|systemd-shutdown|Starting.*[Rr]eboot|Power|MCE|Hardware Error|EDAC|I/O error|Under-voltage|Throttl|GPU hang|i915|drm' | \
    tail -200 || true
} | tee "$OUT_DIR/04-reboot-keywords.txt"

section "current-boot-dmesg-filters"
{
  if have dmesg; then
    sudo_wrap dmesg -T 2>/dev/null | \
      grep -Ei 'mce|hardware|thermal|watchdog|oom|killed process|gpu|drm|i915|hang|reset|panic|BUG|ECC|EDAC|nvme|ata|I/O error|Under-voltage|throttl|RAS|Machine check' | \
      tail -200 || true
  fi
} | tee "$OUT_DIR/05-dmesg-filters.txt"

section "kiosk-service"
{
  systemctl show hikvision-kiosk.service \
    -p Id -p ActiveState -p SubState -p Result -p NRestarts \
    -p StatusText -p ExecMainStatus -p ExecMainCode -p OOMPolicy \
    -p MemoryCurrent -p MemoryHigh -p MemoryMax -p TasksCurrent \
    -p WatchdogTimestampMonotonic -p WatchdogUSec \
    -p FragmentPath 2>/dev/null || true
  printf '\n--- status ---\n'
  systemctl status hikvision-kiosk.service --no-pager -l 2>/dev/null | head -80 || true
  printf '\n--- this boot unit journal ---\n'
  sudo_wrap journalctl -u hikvision-kiosk.service -b -n 150 --no-pager 2>/dev/null || true
  printf '\n--- previous boot unit journal ---\n'
  sudo_wrap journalctl -u hikvision-kiosk.service -b -1 -n 150 --no-pager 2>/dev/null || true
} | tee "$OUT_DIR/06-kiosk-service.txt"

section "stability-config"
{
  printf '--- /etc/hikvision-kiosk/runtime.env ---\n'
  if [ -f /etc/hikvision-kiosk/runtime.env ]; then
    cat /etc/hikvision-kiosk/runtime.env
  else
    printf 'missing\n'
  fi
  printf '\n--- package / binary ---\n'
  dpkg -l 'guiyi-hikvision-kiosk' 2>/dev/null || true
  if [ -x /usr/local/bin/hikvision-kiosk ]; then
    QT_QPA_PLATFORM=offscreen /usr/local/bin/hikvision-kiosk --version 2>/dev/null || true
  fi
  printf '\n--- hardware watchdog ---\n'
  lsmod | grep -E 'iTCO|watchdog' || true
  ls -l /dev/watchdog* 2>/dev/null || true
  systemctl is-enabled hikvision-hardware-watchdog.service 2>/dev/null || true
  systemctl status hikvision-hardware-watchdog.service --no-pager 2>/dev/null | head -30 || true
  if [ -f /etc/systemd/system.conf.d/50-hikvision-hardware-watchdog.conf ]; then
    cat /etc/systemd/system.conf.d/50-hikvision-hardware-watchdog.conf
  elif [ -f /usr/local/share/hikvision-kiosk/stability/50-hikvision-hardware-watchdog.conf ]; then
    printf 'example present but may not be installed into /etc/systemd/system.conf.d/\n'
    cat /usr/local/share/hikvision-kiosk/stability/50-hikvision-hardware-watchdog.conf
  fi
  printf '\n--- systemd watchdog settings ---\n'
  systemctl show -p RuntimeWatchdogUSec -p RebootWatchdogUSec -p KExecWatchdogUSec 2>/dev/null || true
} | tee "$OUT_DIR/07-stability-config.txt"

section "resources"
{
  free -h
  swapon --show 2>/dev/null || true
  df -h / /var /var/log 2>/dev/null || df -h
  printf '\n--- top memory ---\n'
  ps aux --sort=-%mem 2>/dev/null | head -20 || true
} | tee "$OUT_DIR/08-resources.txt"

section "hardware-health"
{
  printf '--- CPU / GPU ---\n'
  lscpu 2>/dev/null | head -30 || true
  grep -E 'model name|microcode|cpu MHz' /proc/cpuinfo 2>/dev/null | head -10 || true
  lspci -nn 2>/dev/null | grep -Ei 'vga|3d|display' || true
  printf '\n--- temperatures ---\n'
  if have sensors; then
    sensors 2>/dev/null || true
  fi
  for t in /sys/class/thermal/thermal_zone*/temp; do
    [ -f "$t" ] || continue
    printf '%s=%s\n' "$t" "$(cat "$t" 2>/dev/null)"
  done
  printf '\n--- SMART ---\n'
  if have smartctl; then
    for d in /dev/nvme0n1 /dev/sda /dev/sdb /dev/mmcblk0; do
      [ -b "$d" ] || continue
      printf '### %s ###\n' "$d"
      sudo_wrap smartctl -H "$d" 2>/dev/null || true
      sudo_wrap smartctl -A "$d" 2>/dev/null | head -80 || true
    done
  else
    printf 'smartctl not installed\n'
  fi
  printf '\n--- mcelog / rasdaemon ---\n'
  if have mcelog; then
    sudo_wrap mcelog --client 2>/dev/null | tail -50 || true
  fi
  systemctl is-active rasdaemon 2>/dev/null || true
  sudo_wrap journalctl -u rasdaemon -b -n 50 --no-pager 2>/dev/null || true
} | tee "$OUT_DIR/09-hardware-health.txt"

section "sysstat-snapshot"
{
  if have sar; then
    sar -q 2>/dev/null | tail -40 || true
    printf '\n'
    sar -r 2>/dev/null | tail -40 || true
    printf '\n'
    sar -u 2>/dev/null | tail -40 || true
  else
    printf 'sysstat/sar not available\n'
  fi
} | tee "$OUT_DIR/10-sysstat.txt"

section "verdict-hints"
{
  cat <<'EOF'
Interpretation cheat-sheet (see also docs/REBOOT_DIAGNOSIS.md):

1) Service-only restart (software session recovery, NOT machine reboot):
   - last/reboot history quiet, but hikvision-kiosk NRestarts climbs
   - journal shows systemd watchdog kill / WatchdogSec=15s / Result=watchdog
   - screen briefly blanks then returns without BIOS/POST

2) Software-triggered FULL reboot:
   - journal has "Starting Reboot" / user or hikvision-kiosk-power reboot
   - OR systemd RuntimeWatchdogSec fired ("Watchdog missed" then reboot)
   - previous boot ends with orderly systemd-shutdown

3) Hardware / power / firmware:
   - unclean shutdown: previous boot journal ends abruptly with no shutdown sequence
   - MCE / EDAC / Machine check / thermal trip / disk I/O reset
   - GPU/i915 hang followed by hard lock then power cycle
   - identical software on peer host remains stable

Collect peer host with the same script for A/B comparison.
EOF
} | tee "$OUT_DIR/11-verdict-hints.txt"

ARCHIVE="$OUT_DIR.tar.gz"
tar -C "$(dirname "$OUT_DIR")" -czf "$ARCHIVE" "$(basename "$OUT_DIR")" 2>/dev/null || true

section "done"
printf 'Host=%s\nOutputDir=%s\nArchive=%s\n' "$HOST_LABEL" "$OUT_DIR" "$ARCHIVE"
printf 'Attach the archive or paste 01/04/06/07/09 when asking for analysis.\n'
