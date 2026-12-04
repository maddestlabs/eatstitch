# Eatstitch Technical Architecture

This document defines the modular C++20 / WebAssembly architecture for **Eatstitch**, built to share the lightweight WebGPU + WebGL2 vector foundation proven in **SolEngine** and **Eatsbits**.

---

## 1. Architectural Overview

```text
  [ Ink/Stitch .svg / .pes ]          [ Gemini Chat (Function Calling + Vision) ]
              │                                          │
              ▼                                          ▼
  ┌─────────────────────────┐          ┌─────────────────────────────────┐
  │  1. SVG DOM & Extractor │◄────────►│  Headless EmbroideryAPI (Undo)  │
  │  pugixml + inkstitch:*  │          │  Query / Mutate / Clipper2 Ops  │
  └───────────┬─────────────┘          └─────────────────────────────────┘
              │  EmbroideryDocument (layers, elements, commands, params)
              ▼
  ┌─────────────────────────┐
  │  2. Geometry Kernel     │  Clipper2 (integer-exact offsets, booleans, clipping)
  └───────────┬─────────────┘
              │  Normalized 2D polygons / rails / rungs (in 0.1 mm units)
              ▼
  ┌─────────────────────────┐
  │  3. Stitch Engine       │  Running, Satin, Auto-Fill (Eulerian), Underlay, Routing
  └───────────┬─────────────┘
              │  StitchPlan (color blocks, stitches, jumps, trims, stops)
              ├──────────────────────────────┐
              ▼                              ▼
  ┌─────────────────────────┐    ┌─────────────────────────┐
  │  4. GPU Thread Renderer │    │  5. Machine Format I/O  │
  │  WebGPU + WebGL2 (iPad) │    │  .pes/.pec, .dst, .jef  │
  └─────────────────────────┘    └─────────────────────────┘
```

---

## 2. Subsystem Breakdown

### 2.1 SVG DOM & `inkstitch:*` Compatibility (`include/eatstitch/svg/`)
- **Why not NanoSVG?** NanoSVG strips unknown XML attributes (`inkstitch:*`, `inkscape:*`), flattens `<g>` layer trees, ignores `<use>` command connectors, and cannot round-trip save back to `.svg`.
- **Chosen Stack (~80–100 KB WASM total):**
  - **`pugixml`** (MIT, 3 files): Preserves the complete XML DOM losslessly so edits made on an iPad can be saved back to `.svg` without corrupting Inkscape metadata.
  - **Custom SVG Path & Transform Extractor:** Parses `d="..."` (all SVG commands `M/L/H/V/C/S/Q/T/A/Z` and basic shapes) into cubic Béziers, resolves nested `<g transform="...">` stacks, parses inline `style` + `<style>` CSS classes (including `stroke-dasharray`), and converts coordinates into exact **millimeters** using Inkscape's `96 DPI` and `viewBox` rules.

### 2.2 Computational Geometry Kernel (`include/eatstitch/geom/`)
- Replaces Ink/Stitch's `shapely` (GEOS) dependency with **`Clipper2`** (BSL-1.0, small, zero-dependency C++, compiles cleanly to WASM).
- Operates in **integer-scaled coordinates** (e.g., `0.001 mm` or `0.01 mm` fixed precision) to eliminate floating-point robustness bugs during:
  - Polygon offsetting / insetting (underlays, contour fills, pull compensation).
  - Boolean union / difference / intersection (handling holes, overlapping fills, trim-under regions).
  - Scanline / hatch line clipping for tatami fills.
- Includes a small (~300 line) pure C++20 graph utility header (BFS/Dijkstra shortest paths, connected components, Hierholzer Eulerian trail) to replace Ink/Stitch's `networkx` usage.

### 2.3 Stitch Generation Engine (`include/eatstitch/stitch/`)
All stitch generators operate deterministically in physical millimeters and output a `StitchPlan` consisting of `ColorBlock`s and `StitchCommand`s (`STITCH`, `JUMP`, `TRIM`, `STOP`, `COLOR_CHANGE`, `END`).
- **Running / Bean / Triple / Ripple Stitch:** Path sampling by max stitch length, dashed-stroke detection, bean/triple back-and-forth passes.
- **Satin Column:**
  - Dual-rail + rung pairing (matching Ink/Stitch's subpath convention).
  - Center-walk, contour, and zig-zag underlays.
  - Pull compensation (absolute mm + percentage), short stitches on tight inner curves, auto-split for wide satins (> 7 mm).
  - Satin Auto-Route (bridging/splitting connected satin segments cleanly).
- **Tatami / Auto-Fill:**
  - Angled scanline fill with configurable row spacing, stitch length, stagger, and skip-last.
  - Graph-based **Auto-Fill underpath routing** (traveling underneath future fill segments around holes to avoid jump stitches).
  - Fill underlays (contour + perpendicular tatami underlay) and lock-in / lock-out stitches.
- **Stitch Plan Optimization:**
  - Trim / jump thresholds, nearest-point entry/exit ordering, lock stitches before trims/color changes.

### 2.4 Machine Format I/O (`include/eatstitch/io/`)
- **Primary Target:** Brother **`.pes` / `.pec`** (v1 / v6 header, PEC stitch encoding, Brother 64-color thread table mapping, hoop bounds validation, jump/trim encoding).
- **Secondary Targets:** `.dst` (Tajima universal fallback), `.jef` (Janome), `.exp` (Melco), `.vp3` (Husqvarna/Pfaff).
- **References:** Cross-checked against Ink/Stitch's `pystitch` (`pyembroidery`) and `simpsoka/zigzag`'s compact Rust `.pes`/`.pec` serializer.

### 2.5 Rendering & Simulator (`include/eatstitch/render/`)
- Reuses SolEngine's dual-backend strategy:
  - **WebGPU (WGSL)** for desktop native (`wgpu-native` / Dawn) and modern browsers.
  - **Standalone WebGL2 (OpenGL ES 3.0)** for older iPads / Safari 15.2+ without requiring COOP/COEP or `SharedArrayBuffer`.
- **Realistic 3D Stitch Preview:** Instanced stitch capsules shaded with directional thread twist/sheen (anisotropic highlight along stitch direction), subtle drop shadow onto fabric, and live stitch-out playback scrubbing (play/pause, speed, scrub to any stitch index, highlight jumps/trims).
- **Vector Overlay:** Crisp hoop boundary, grid (mm/inches), SVG outlines, satin rungs, and entry/exit markers.

### 2.6 Touch-First UI (`include/eatstitch/ui/`)
- Designed for **iPad touch + Apple Pencil** as well as desktop mouse/keyboard:
  - Pinch-to-zoom, two-finger pan, tap-to-select shapes or color blocks.
  - Collapsible side inspector with Ink/Stitch-familiar parameter sliders/toggles (live preview on drag).
  - Stitch Sequence / Layer drawer for reordering, hiding, and recoloring thread blocks.
  - Bottom stitch-simulator transport bar and one-tap `.pes` / `.svg` export.

### 2.7 Headless EmbroideryAPI & Gemini Copilot (`include/eatstitch/api/`, `include/eatstitch/ai/`)
- Replaces a heavy Inkscape-style vector UI and avoids embedding a scripting VM by exposing all mission-critical embroidery operations through a **single, undo-tracked, JSON-serializable C++ `EmbroideryAPI`**.
- **Gemini Function Calling + Vision:** The chat drawer sends conversation context, compact `DocumentSummary` metrics, an optional downscaled canvas PNG snapshot, and schema-enforced `functionDeclarations` to the Gemini API (BYOK).
- **Atomic AI Turns:** All tool calls in a Gemini turn execute inside one undo transaction over the `pugixml` DOM, immediately re-stitching and returning updated stitch/jump/hoop diagnostics so Gemini can self-correct.
- **Async Platform Transport:** Single-threaded async JS `fetch()` bridge on WebGL2/iPad Safari (zero `SharedArrayBuffer`) and native async HTTP (`WinHttp`) on desktop.
- See [docs/GEMINI_COPILOT.md](docs/GEMINI_COPILOT.md) for the full tool surface and turn lifecycle.

---

## 3. Target Footprint & Performance Budgets

| Metric | Target |
| :--- | :--- |
| **WASM + JS WebGL2 Bundle (gzipped)** | < 2 MB |
| **Native Desktop Binary** | < 3 MB |
| **Interactive Re-stitch Latency (typical 15k-stitch design)** | < 30 ms |
| **Canvas Frame Rate (older iPad WebGL2)** | 60 FPS |
| **Coordinate Resolution** | 0.01 mm internal / 0.1 mm machine export |
