#!/usr/bin/env bash
# Eatstitch Pi Zero Wi-Fi-to-USB Bridge Setup Script
# Target: Raspberry Pi Zero / Zero 2 W running Raspberry Pi OS Lite (Bookworm/Bullseye)
# Usage:  sudo ./setup.sh

set -euo pipefail

if [[ "${EUID}" -ne 0 ]]; then
  echo "Please run as root: sudo ./setup.sh" >&2
  exit 1
fi

SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
INSTALL_DIR="/opt/eatstitch-bridge"
DATA_DIR="/var/lib/eatstitch-bridge"
WEB_DIR="${DATA_DIR}/web"
MOUNT_DIR="/mnt/eatstitch-usb"
USB_IMAGE="${DATA_DIR}/usb_disk.img"
USB_SIZE_MB="${EATSTITCH_USB_SIZE_MB:-64}"

echo "==> [1/6] Locating boot configuration..."
if [[ -f /boot/firmware/config.txt ]]; then
  BOOT_CONFIG="/boot/firmware/config.txt"
elif [[ -f /boot/config.txt ]]; then
  BOOT_CONFIG="/boot/config.txt"
else
  echo "Could not find /boot/firmware/config.txt or /boot/config.txt" >&2
  exit 1
fi

echo "==> [2/6] Enabling dwc2 USB OTG gadget overlay in ${BOOT_CONFIG}..."
if ! grep -qE '^dtoverlay=dwc2' "${BOOT_CONFIG}"; then
  printf '\n# Eatstitch Pi Bridge: enable USB OTG gadget mode\ndtoverlay=dwc2\n' >> "${BOOT_CONFIG}"
fi

if ! grep -qE '^dwc2$' /etc/modules; then
  echo "dwc2" >> /etc/modules
fi

echo "==> [3/6] Installing required system packages (dosfstools, avahi-daemon)..."
apt-get update -qq
apt-get install -y -qq dosfstools avahi-daemon python3

echo "==> [4/6] Creating ${USB_SIZE_MB} MB MBR-partitioned FAT32 virtual USB image..."
mkdir -p "${INSTALL_DIR}" "${DATA_DIR}" "${WEB_DIR}" "${MOUNT_DIR}"

if [[ ! -f "${USB_IMAGE}" ]]; then
  dd if=/dev/zero of="${USB_IMAGE}" bs=1M count="${USB_SIZE_MB}" status=none

  # Create a standard DOS/MBR partition table with a single FAT32 LBA (type c)
  # partition starting at sector 2048 (1 MiB). Brother machines strongly prefer
  # MBR-partitioned FAT32 drives over raw/GPT images.
  sfdisk --quiet "${USB_IMAGE}" <<'EOF'
label: dos
start=2048, type=c
EOF

  LOOP_DEV="$(losetup --find --show --partscan "${USB_IMAGE}")"
  cleanup_loop() {
    losetup -d "${LOOP_DEV}" 2>/dev/null || true
  }
  trap cleanup_loop EXIT

  # Wait briefly for kernel to create loopXp1 node
  for _ in 1 2 3 4 5; do
    [[ -b "${LOOP_DEV}p1" ]] && break
    sleep 0.2
  done

  mkfs.vfat -F 32 -n EATSTITCH "${LOOP_DEV}p1" >/dev/null
  losetup -d "${LOOP_DEV}"
  trap - EXIT
  echo "    Created ${USB_IMAGE} (${USB_SIZE_MB} MB FAT32, label=EATSTITCH)"
else
  echo "    Existing ${USB_IMAGE} found — keeping intact."
fi

echo "==> [5/6] Installing bridge server and systemd service..."
install -m 0755 "${SCRIPT_DIR}/bridge_server.py" "${INSTALL_DIR}/bridge_server.py"
install -m 0644 "${SCRIPT_DIR}/eatstitch-bridge.service" /etc/systemd/system/eatstitch-bridge.service

systemctl daemon-reload
systemctl enable avahi-daemon >/dev/null 2>&1 || true
systemctl enable eatstitch-bridge.service

echo "==> [6/6] Setup complete!"
cat <<'EOF'

Next steps:
  1. Reboot the Pi so the dwc2 USB OTG overlay activates:
       sudo reboot
  2. BEFORE plugging into your Brother machine, verify your 5V USB Power Blocker
     (or taped Pin 1) using the safety test in docs/PI_ZERO_WIFI_BRIDGE.md!
  3. Open http://eatstitch-pi.local in your iPad or PC browser to test uploads.
  4. (Optional) Deploy Eatstitch's WebGL2 build to /var/lib/eatstitch-bridge/web/
     for same-origin iPad Safari hosting.
EOF
