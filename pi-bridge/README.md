# Eatstitch Pi Zero Wi-Fi-to-USB Bridge

Turns a **Raspberry Pi Zero 2 W** into a Wi-Fi-accessible virtual FAT32 USB flash drive for non-Wi-Fi Brother embroidery machines, and optionally hosts Eatstitch's standalone WebGL2 build on the same origin (`http://eatstitch-pi.local`) for zero-friction iPad Safari access.

> **IMPORTANT — HARDWARE SAFETY FIRST:**
> Read **[docs/PI_ZERO_WIFI_BRIDGE.md](../docs/PI_ZERO_WIFI_BRIDGE.md)** before plugging a Pi Zero into your Brother machine. You **must** block the +5V wire (Pin 1) on the USB data cable when powering the Pi from a wall adapter so the Pi cannot back-power your embroidery machine.

## Files

| File | Purpose |
| :--- | :--- |
| `setup.sh` | Idempotent Raspberry Pi OS setup script (enables `dwc2` OTG gadget, creates a 64 MB MBR FAT32 disk image, installs the systemd service). |
| `bridge_server.py` | Zero-dependency Python 3 HTTP server (`/api/status`, `/api/files`, `/api/upload`, `/api/remount`) that safely detaches, writes, syncs, and re-attaches the virtual USB drive. Includes a built-in test upload UI and serves Eatstitch's static WebGL2 files when present. |
| `eatstitch-bridge.service` | `systemd` service unit installed to `/etc/systemd/system/`. |
| `deploy-web.ps1` | PowerShell helper to copy Eatstitch's compiled `build-webgl/` output to the Pi for same-origin iPad Safari hosting. |

## Quick Start

```bash
scp -r pi-bridge pi@eatstitch-pi.local:~/pi-bridge
ssh pi@eatstitch-pi.local "cd ~/pi-bridge && sudo ./setup.sh && sudo reboot"
```

Then open **`http://eatstitch-pi.local`** from your iPad or computer.
