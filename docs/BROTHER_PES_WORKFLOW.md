# Brother `.pes` / `.pec` Format & iPad Workflow

Eatstitch targets **Brother embroidery machines** as its primary hardware target and **older iPads (Safari 15.2+ WebGL2)** as its primary portable client.

---

## 1. Brother `.pes` / `.pec` Technical Constraints

- **Coordinate Unit:** `0.1 mm` per stitch unit (`10 units = 1 mm`).
- **Max Single Stitch Delta:**
  - Normal 1-byte PEC stitch delta: `-63` to `+63` (`±6.3 mm`).
  - Long 2-byte PEC stitch / jump delta: `-2047` to `+2047` (`±204.7 mm`).
  - Automatic jump-stitch splitting is required for moves exceeding safe machine step limits.
- **Color Palette:** PEC uses a fixed **64-color Brother thread index table**. Every RGB color block from an SVG must be mapped to the closest Brother thread index (using perceptual Lab/Delta-E distance) while optionally storing richer thread metadata in the PES v6 header.
- **Hoop Centering & Bounds:** Brother machines expect designs centered at `(0, 0)` within the selected hoop area. Common Brother hoop presets to include:
  - **4 × 4 in** (`100 × 100 mm`)
  - **5 × 7 in** (`130 × 180 mm`)
  - **6 × 10 in** (`160 × 260 mm`)
  - **8 × 12 in** (`200 × 300 mm`)
  - Warn clearly in the UI if any stitch falls outside the active hoop boundary.
- **Trims & Lock Stitches:**
  - Older / entry-level Brother machines may not have an automatic thread trimmer; lock stitches (tie-in / tie-out) are essential before jumps and color changes so threads don't unravel when trimmed manually.
  - On trim-capable Brother machines, emit proper PEC trim/jump sequences when jump distance exceeds the user's trim threshold (default `~2–3 mm`).

---

## 2. iPad → Brother Machine Workflow

Because Eatstitch runs in Safari on iPadOS (via the standalone single-threaded WebGL2 build):

1. **Open Design:** Tap **Open** to pick an existing Ink/Stitch `.svg` or `.pes` file from **iPadOS Files / iCloud Drive**.
2. **Inspect & Edit Live:**
   - Pan/zoom with touch gestures; scrub the 3D stitch-out simulator to verify stitch order, underlay, and jump stitches.
   - Tap any shape or color block to adjust density, angle, underlay, pull compensation, or Brother thread color with instant recalculation.
   - Verify hoop fit against the selected Brother hoop overlay (`100×100 mm`, `130×180 mm`, etc.).
3. **Export `.pes`:**
   - Tap **Export `.pes`** → browser downloads the `.pes` file directly into iPadOS **Files**.
   - **USB Transfer:** Copy from Files onto a Lightning/USB-C thumb drive plugged into the iPad, then plug into the Brother machine.
   - **Direct Wi-Fi Transfer via Pi Zero Bridge (Non-Wi-Fi Brother models):** Send `.pes` files straight over local Wi-Fi to a Raspberry Pi Zero 2 W acting as a virtual USB thumb drive — see [PI_ZERO_WIFI_BRIDGE.md](PI_ZERO_WIFI_BRIDGE.md) and [`pi-bridge/`](../pi-bridge/).
   - **Wireless Transfer (WLAN / Skitch models):** Open the exported `.pes` in Brother's companion app or transfer over local network.
4. **Optional Round-Trip:** Tap **Save `.svg`** to write updated `inkstitch:*` parameters back to the SVG for later editing in desktop Ink/Stitch.
