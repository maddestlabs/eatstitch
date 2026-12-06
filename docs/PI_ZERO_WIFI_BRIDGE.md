# Raspberry Pi Zero Wi-Fi USB Bridge for Brother Machines

This guide explains how to turn a **Raspberry Pi Zero 2 W** (~$15–$20) into a **Wi-Fi-to-USB bridge** for non-Wi-Fi Brother embroidery machines (e.g., PE535, PE800, SE600, SE700, SE1900, etc.) so you can send `.pes` files directly from **Eatstitch** (iPad or desktop) over local Wi-Fi—no more swapping physical thumb drives.

The companion software lives in [`pi-bridge/`](../pi-bridge/).

---

## 1. How It Works

When plugged into your Brother machine's **USB-A flash drive port**, the Raspberry Pi Zero runs Linux's USB OTG **Mass Storage Gadget** (`dwc2` + `g_mass_storage`). To the Brother machine, the Pi looks 100% identical to a standard FAT32 USB thumb drive.

```text
┌───────────────────────────┐   Wi-Fi (HTTP)   ┌─────────────────────────────┐   USB Data ONLY   ┌─────────────────────┐
│ Eatstitch (iPad / PC)     │ ───────────────► │ Raspberry Pi Zero 2 W       │ ────────────────► │ Brother Machine     │
│ Tap "Send to Brother"     │  POST /api/upload│ • eatstitch-bridge daemon   │  (5V pin blocked!)│ USB-A Flash Port    │
└───────────────────────────┘                  │ • 64 MB MBR FAT32 disk img  │                   │ Sees standard USB   │
                                               └──────────────▲──────────────┘                   └─────────────────────┘
                                                              │
                                                     5V / 2A Wall Adapter
                                                       (PWR IN port)
```

### Why the "Virtual Unplug → Write → Replug" Cycle Matters
FAT32 is **not** a multi-host filesystem. If Linux writes to the disk image while the Brother machine has it mounted, two bad things happen:
1. The Brother machine caches the FAT32 directory listing and **won't see the new `.pes` file**.
2. Concurrent writes can corrupt the FAT32 filesystem.

`pi-bridge/bridge_server.py` avoids both issues automatically:
1. Receives the `.pes` file over Wi-Fi.
2. **Detaches** the virtual USB drive (`modprobe -r g_mass_storage`).
3. Mounts the local FAT32 disk image, writes the `.pes` file, runs `sync`, and cleanly unmounts it.
4. **Re-attaches** the virtual USB drive (`modprobe g_mass_storage ...`).
5. The Brother machine detects a fresh USB insertion and displays the new `.pes` file within **1–2 seconds**.

> **Note for older USB-B ("PC-Link") Brother models (e.g., PE770, SE400):**
> If your machine connects to a PC via a square USB-B port (where the machine itself appears as a drive on a computer), the Pi acts as a normal USB Host instead of a gadget. This guide and `pi-bridge/` target the much more common **USB-A flash drive port**.

---

## 2. Optimal Hardware Shopping List

| Component | Recommended Spec | Why |
| :--- | :--- | :--- |
| **Board** | **Raspberry Pi Zero 2 W** (~$15–$20) | Quad-core CPU boots in ~15–20s (vs ~60s on original Zero W), snappy Wi-Fi + HTTP, full USB OTG gadget support on its `USB` data port. |
| **Power Supply** | **5V / 2A Micro-USB wall adapter** | Powers the Pi reliably through Wi-Fi TX spikes (~400–500 mA) without browning out or stressing the Brother machine's USB port. |
| **USB Data Cable** | **Short USB-A to Micro-USB *data* cable** (0.3–0.5 m) | Connects the Pi's **`USB` (data)** port to the Brother machine's USB-A port. Confirm it is a *data* cable, not a charge-only cable. |
| **5V Power Blocker** *(CRITICAL)* | **USB-A Power Blocker** (e.g., PortaPow *Power Blocker* / "No-Power, Data-Only" adapter) — *or* Kapton tape on Pin 1 | **Prevents the Pi's 5V wall adapter from back-powering your Brother machine's USB port!** See Section 3 below. |
| **microSD Card** | **16–32 GB High-Endurance** (e.g., SanDisk Max Endurance) | Reliable under frequent power-offs; pair with read-only OverlayFS (Section 5) so flipping a power strip never corrupts the OS. |

> **Why not an ESP32-S3?**
> An ESP32-S3 (~$5–$10) boots in ~1 second and draws less power, so it *can* be built as a Wi-Fi USB stick with TinyUSB + FatFs. However, it requires custom C firmware and is harder to debug with picky Brother USB hosts. A **Pi Zero 2 W** uses Linux's battle-tested USB gadget stack, serves Eatstitch's WebGL2 files directly, and is trivial to maintain.

---

## 3. CRITICAL: Power Isolation & Protecting Your Brother Machine

> **READ THIS BEFORE PLUGGING ANYTHING INTO YOUR BROTHER MACHINE.**

### Why You Must Block 5V on the Data Cable
On every Raspberry Pi Zero (Zero, Zero W, and Zero 2 W), the **`PWR IN`** port and the **`USB` (data)** port have their **+5V rails wired directly together on the PCB** with **no blocking diode**.

That creates two hazards if you don't isolate power:
1. **Back-powering the Brother machine (most dangerous):** If the Pi is powered by a 5V wall adapter on `PWR IN` *and* connected with a normal 4-wire cable from `USB` to the Brother machine, **the Pi's 5V supply feeds directly into the Brother machine's USB-A 5V rail**. When the Brother machine is switched OFF (or booting), back-feeding 5V into its USB power regulator can cause erratic behavior or damage the machine's mainboard.
2. **Powering the Pi from the Brother USB port (not recommended for Zero 2 W):** A Pi Zero 2 W draws ~150–350 mA idle and spikes near ~500 mA during boot and Wi-Fi transmit. Most Brother USB-A ports are rated for 500 mA max (designed for 50 mA flash drives). Drawing too much current risks Pi brownouts, SD card corruption, or tripping the Brother machine's USB overcurrent protection.

### The Safe Setup: Dedicated Wall Power + Blocked 5V on Data Cable

```text
                 Raspberry Pi Zero 2 W (top view, ports facing down)
                ┌───────────────────────────────────────────────────┐
                │                                                   │
                │   [mini HDMI]       [USB (Data)]      [PWR IN]    │
                └──────────────────────────┬────────────────┬───────┘
                                           │                │
                              Micro-USB    │                │  Micro-USB
                              Data Cable   │                │  5V / 2A
                                           ▼                ▼
                                 ┌──────────────────┐   ┌──────────┐
                                 │ 5V POWER BLOCKER │   │   Wall   │
                                 │  (Pin 1 CUT!)    │   │ Adapter  │
                                 │ D-, D+, GND pass │   └──────────┘
                                 └─────────┬────────┘
                                           │
                                           ▼
                                  Brother USB-A Port
```

### Option A: Buy a USB-A Power Blocker (Easiest & Safest)
Search for a **"USB-A Power Blocker"** or **"USB Data-Only / No-Power Adapter"** (commonly sold for 3D printers / OctoPrint to stop Raspberry Pis from back-powering printer mainboards, e.g., *PortaPow USB Power Blocker* or *TH3D USB Power Blocker*).

> **WARNING — Do NOT buy a "USB Data Blocker" ("USB Condom")!**
> - **Power Blocker** = **cuts +5V (Pin 1)**, passes **D-, D+, GND** → **THIS IS WHAT YOU WANT.**
> - **Data Blocker** = cuts D-/D+, passes +5V → **WRONG!** That is for public phone charging stations and will completely break USB communication while still back-powering your machine.

### Option B: Tape Pin 1 (+5V) on the USB-A Plug (DIY, $0)
If you prefer a DIY fix, place a thin (~1.5 mm wide) strip of **Kapton tape** (polyimide tape — best because it's thin and won't peel) or electrical tape cleanly over **Pin 1 (+5V)** inside the **USB-A** plug that goes into the Brother machine.

Looking **straight into the open end of a standard USB-A male plug**, with the **plastic tongue on the BOTTOM** and the **4 gold contact pads facing UP**:

```text
    ┌───────────────────────────┐
    │                           │   ← Empty space (top)
    │  [ 1 ]  [ 2 ]  [ 3 ]  [ 4 ]│   ← Gold pins on top of plastic tongue
    └───┬──────┬──────┬──────┬──┘
        │      │      │      │
      Pin 1  Pin 2  Pin 3  Pin 4
      +5V     D-     D+     GND
     (TAPE!) (KEEP) (KEEP) (KEEP)
```

- **Pin 1 (+5V / VBUS):** Leftmost pin (when plastic tongue is at the bottom, looking into the plug). **COVER THIS PIN COMPLETELY.**
- **Pin 2 (D-):** Keep exposed.
- **Pin 3 (D+):** Keep exposed.
- **Pin 4 (GND):** Rightmost pin. **MUST stay exposed** — USB differential signaling requires a shared ground reference!

### Mandatory Safety Verification Test (Do This BEFORE Plugging Into the Brother!)
Verify your power blocker or taped pin in 10 seconds before it ever touches your embroidery machine:

1. **Unplug** the Pi's `PWR IN` wall adapter so the Pi is completely off.
2. Connect the Pi's **`USB` (data)** port through your **power blocker / taped cable** into a regular **5V USB phone charger or PC USB port**.
3. **Check the Pi's green LED:**
   - **PASS:** The Pi stays **completely dead / dark** (zero lights). 5V is successfully blocked!
   - **FAIL:** The Pi's green LED lights up or blinks. **STOP — 5V is still connected!** Re-check your adapter (make sure it's a Power Blocker, not a Data Blocker) or re-tape Pin 1.
4. Now plug the wall adapter into **`PWR IN`** while the power-blocked data cable is connected to a PC:
   - **PASS:** The Pi boots, and your PC detects a removable USB flash drive named `EATSTITCH`!
5. Only after both checks pass should you plug the data cable into your Brother machine.

---

## 4. Software Setup on the Pi Zero 2 W

### Step 1: Flash Raspberry Pi OS Lite
1. Use **Raspberry Pi Imager** to flash **Raspberry Pi OS Lite (32-bit or 64-bit, Bookworm)** onto your microSD card.
2. In Imager's **OS Customisation** settings before writing:
   - **Hostname:** `eatstitch-pi` (so it's reachable at `http://eatstitch-pi.local`)
   - **Username / Password:** e.g., `pi` + your password
   - **Wi-Fi:** Enter your 2.4 GHz home Wi-Fi SSID and password (Pi Zero 2 W is 2.4 GHz only!)
   - **Services:** Enable **SSH** (password or public key)
3. Boot the Pi (powered via `PWR IN`) and wait ~30–60 seconds on first boot.

### Step 2: Copy `pi-bridge/` and Run `setup.sh`
From your PC/Mac terminal:

```bash
scp -r pi-bridge pi@eatstitch-pi.local:~/pi-bridge
ssh pi@eatstitch-pi.local "cd ~/pi-bridge && sudo ./setup.sh"
```

Then reboot the Pi so the `dwc2` USB OTG overlay activates:

```bash
ssh pi@eatstitch-pi.local "sudo reboot"
```

### What `setup.sh` Does
- Enables `dtoverlay=dwc2` in `/boot/firmware/config.txt` (or `/boot/config.txt` on older releases) and adds `dwc2` to `/etc/modules`.
- Creates a **64 MB MBR-partitioned FAT32** disk image at `/var/lib/eatstitch-bridge/usb_disk.img` labeled `EATSTITCH`.
  - *Why MBR + 64 MB FAT32?* Brother machines are notoriously picky: many reject exFAT, GPT partitions, or drives > 32 GB. A 64 MB MBR FAT32 image is universally accepted, holds hundreds of `.pes` files, and mounts/syncs in milliseconds.
- Installs `bridge_server.py` to `/opt/eatstitch-bridge/` and enables the `eatstitch-bridge` `systemd` service on port **80** (or port **8080** if configured).
- Creates `/var/lib/eatstitch-bridge/web/` where you can drop Eatstitch's compiled `build-webgl/` files for same-origin iPad access.

### Step 3: Test in a Browser
Open **`http://eatstitch-pi.local`** on your iPad or PC:
- If you haven't copied Eatstitch's WebGL2 build yet, `bridge_server.py` serves a lightweight built-in upload page so you can immediately drop a `.pes` file and confirm it appears on your Brother machine!

---

## 5. Recommended: Protect the SD Card with Read-Only OverlayFS

Since embroidery machines are often plugged into a craft-room power strip that gets flipped off without running `sudo shutdown`, enabling Raspberry Pi OS's built-in **OverlayFS** makes the Pi virtually immune to SD card corruption.

1. Run `sudo raspi-config` on the Pi.
2. Go to **Performance Options → Overlay File System** → Enable OverlayFS (and keep the boot partition read-only).
3. **Important:** When OverlayFS is active, `/var/lib/eatstitch-bridge/usb_disk.img` lives in RAM (tmpfs), which is actually *ideal* for a Brother transfer bridge:
   - Zero SD card wear!
   - Uploads are even faster!
   - The virtual USB stick starts fresh after a power cycle (your designs stay safely in Eatstitch / iPadOS Files).
   - *(If you prefer designs on the virtual stick to persist across power-offs while keeping the root OS read-only, place `usb_disk.img` on a small dedicated third partition mounted read-write, or skip OverlayFS and run `sudo poweroff` when shutting down.)*

---

## 6. Connecting Eatstitch (iPad Safari WebGL2 & Desktop)

### Why Same-Origin Hosting on the Pi Is Best for iPad Safari
On Windows desktop (`WinHttp`), Eatstitch can `POST` straight to `http://eatstitch-pi.local/api/upload` with no restrictions.

On **iPad Safari**, however, if you open Eatstitch from an **HTTPS** URL (e.g., GitHub Pages or Cloudflare Pages), Safari's **Mixed Content** security policy blocks `fetch()` requests to a plain `http://eatstitch-pi.local` LAN address.

Because Eatstitch's WebGL2 build (`build-webgl.ps1`) is a single-threaded static HTML/JS/WASM bundle (zero COOP/COEP headers needed), the cleanest solution is to **serve Eatstitch directly from the Pi**:

```powershell
# From the repo root on Windows after running .\build-webgl.ps1
.\pi-bridge\deploy-web.ps1 -PiHost eatstitch-pi.local
```

Then on your iPad:
1. Open Safari and visit **`http://eatstitch-pi.local`**.
2. Tap **Share → Add to Home Screen** to pin Eatstitch as a full-screen app icon.
3. Because Eatstitch and `/api/upload` share the exact same origin (`http://eatstitch-pi.local`), there are **zero CORS errors, zero Mixed Content blocks**, and it works completely offline on your local Wi-Fi.

---

## 7. Bridge HTTP API Reference

The daemon listens on port `80` by default (configurable via `EATSTITCH_BRIDGE_PORT` in `/etc/systemd/system/eatstitch-bridge.service`). All `/api/*` endpoints include `Access-Control-Allow-Origin: *` headers.

| Method & Path | Description |
| :--- | :--- |
| `GET /api/status` | Returns JSON with gadget state (`attached`), disk usage, filename count, and list of `.pes`/embroidery files currently on the virtual USB stick. |
| `GET /api/files` | Returns JSON array of files on the virtual USB stick (`name`, `size`, `mtime`). |
| `POST /api/upload?name=design.pes` | Accepts raw binary `.pes` bytes in the request body (or `multipart/form-data` with field `file`). Sanitizes filename to Brother-safe ASCII, detaches USB, writes file, syncs, and re-attaches USB. |
| `DELETE /api/files/{name}` | Removes the named file from the virtual USB stick and cycles the USB gadget. |
| `POST /api/remount` | Forces a detach → re-attach cycle so the Brother machine re-scans the USB stick without changing files. |

### Allowed Extensions & Filename Sanitization
- Accepted extensions: `.pes`, `.pec`, `.dst`, `.jef`, `.exp`, `.vp3`.
- Filenames are sanitized to ASCII `[A-Za-z0-9_-]` (max 32 chars + extension) because older Brother firmware can fail to list or load files with spaces, emoji, or non-ASCII characters.

---

## 8. Troubleshooting

- **Brother machine doesn't see the USB stick at all:**
  - Confirm the cable is plugged into the Pi's **`USB` (inner)** port, **NOT** `PWR IN` (outer).
  - Confirm your Micro-USB cable is a **data** cable (try connecting it to a PC — it should appear as a 64 MB `EATSTITCH` drive).
  - Confirm **GND (Pin 4)** was NOT accidentally covered when taping Pin 1 (+5V).
  - Check `sudo systemctl status eatstitch-bridge` and `lsmod | grep g_mass_storage` via SSH.
- **File uploaded, but Brother screen still shows the old list:**
  - Back out of the USB folder icon on the Brother touchscreen and tap the USB icon again (some Brother models cache the open directory screen until you re-enter it, even after a USB replug).
  - Or call `POST /api/remount` (or click **Re-mount USB** in the bridge web UI).
- **Brother says "Cannot read file" or refuses to open a `.pes`:**
  - Verify the design fits inside your machine's hoop bounds (e.g., `100 × 100 mm` for 4×4 machines) and uses valid PES v1/v6 headers. See [BROTHER_PES_WORKFLOW.md](BROTHER_PES_WORKFLOW.md).
- **Can't reach `http://eatstitch-pi.local` from iPad:**
  - Ensure your iPad and Pi are on the same Wi-Fi subnet (not a Guest Wi-Fi with AP isolation enabled).
  - Try the Pi's IP address directly (check your router's DHCP table).
