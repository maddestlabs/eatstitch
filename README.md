# Eatstitch

> **Lean, Web-First & iPad-First Machine Embroidery Engine**  
> *An Ink/Stitch-compatible C++20 / WebAssembly embroidery digitizer, live 3D stitch simulator, and Brother `.pes` exporter built on the SolEngine / Eatsbits vector core.*

---

## Why Eatstitch?

[Ink/Stitch](https://github.com/inkstitch/inkstitch) has the most proven open-source embroidery workflow and stitch quality available, but its stack (Inkscape + Python + Electron + GEOS + NetworkX) is heavy on older laptops and cannot run natively on tablets or phones.

**Eatstitch** aims to bring Ink/Stitch's proven workflow and stitch accuracy to a **small, fast, cross-platform C++20 + WebAssembly app** that runs smoothly on:
- **Older iPads & mobile browsers** via a standalone single-threaded **WebGL2 (Safari 15.2+)** build (proven by [SolEngine](https://github.com/maddestlabs/solengine)), with no COOP/COEP or SharedArrayBuffer required.
- **Modern web browsers** via **WebGPU**.
- **Native desktop** (Windows / macOS / Linux) via **WebGPU (`wgpu-native` / Dawn)**.

---

## Core Design Principles

1. **First-Class `inkstitch:*` SVG Compatibility:**  
   Never discard digitizing intent. Eatstitch preserves the full XML DOM (via `pugixml`) so existing Ink/Stitch `.svg` files open accurately, retain their `inkstitch:*` parameters, layers, and satin rail/rung geometry, and round-trip cleanly back to Ink/Stitch.
2. **Real-Time Stitch Recalculation:**  
   Compiled C++20 + integer-exact geometry (`Clipper2`) replaces Python + Shapely so stitch plans update live as you tweak density, angle, underlay, or pull compensation—no slow modal preview dialogs.
3. **Brother-First Machine Output:**  
   Rock-solid `.pes` / `.pec` export (plus `.dst`, `.jef`, `.exp`, `.vp3`) with Brother thread palette mapping, hoop bounds checking, and a clean iPadOS Files export workflow.
4. **Chat-First Editing + Lean Visual Canvas (Not an Inkscape Clone):**  
   Keep the binary and UI lean by pairing a touch-friendly 3D stitch preview and quick inspector with a **Gemini API conversational copilot** (native Function Calling + Vision) backed by a headless C++ `EmbroideryAPI`.
5. **Single-Transaction Undo & Diagnostic Feedback:**  
   Every AI edit runs inside an undoable transaction over the `pugixml` DOM and immediately feeds updated stitch counts, jump counts, and hoop-bounds checks back to Gemini.

---

## Planned Repository Structure

```text
eatstitch/
├── README.md                    # Project overview and goals
├── ARCHITECTURE.md              # Technical architecture & subsystem breakdown
├── ROADMAP.md                   # Phased milestones (MVP -> Ink/Stitch parity -> Gemini Copilot)
├── AGENTS.md                    # AI agent & build/test safety policies
├── .gitignore
├── docs/
│   ├── INKSTITCH_COMPAT.md      # inkstitch:* SVG spec, path conventions, round-trip rules
│   ├── BROTHER_PES_WORKFLOW.md  # Brother .pes/.pec constraints & iPad transfer workflow
│   ├── PI_ZERO_WIFI_BRIDGE.md   # Pi Zero 2 W hardware safety & Wi-Fi USB bridge guide
│   └── GEMINI_COPILOT.md        # Headless EmbroideryAPI & Gemini Function Calling spec
├── include/eatstitch/
│   ├── svg/                     # pugixml DOM loader, path/transform/mm-unit extractor
│   ├── geom/                    # Clipper2 wrapper, polygon offsets, clipping, graph utils
│   ├── stitch/                  # Running, Satin, Auto-Fill, Underlay, Pull Comp, Routing
│   ├── io/                      # .pes/.pec, .dst, .jef, .exp, .vp3 serializers & thread tables
│   ├── api/                     # Headless undoable EmbroideryAPI (Query/Mutate/Create)
│   ├── ai/                      # Async Gemini REST client (Function Calling + Vision, BYOK)
│   ├── render/                  # WebGPU / WebGL2 3D thread renderer & stitch simulator
│   └── ui/                      # Touch-first iPad & desktop canvas, inspector, chat drawer
├── src/                         # Matching C++20 implementation tree
├── assets/
│   ├── palettes/                # Brother, Madeira, DMC thread color tables
│   ├── fonts/                   # UI fonts & future pre-digitized satin lettering
│   └── shaders/                 # WGSL / WebGL2 thread sheen & fabric shaders
├── samples/                     # Reference Ink/Stitch .svg & .pes verification designs
├── web/                         # WebGPU web host shell
├── web-webgl/                   # Standalone WebGL2 shell (Safari 15.2+ / older iPad)
├── third_party/                 # Vendored lightweight deps (pugixml, Clipper2, etc.)
├── pi-bridge/                   # Raspberry Pi Zero Wi-Fi-to-USB Brother bridge daemon & setup
└── tools/                       # Build, palette conversion, and inspection scripts
```

---

## Documentation Index

- **[ARCHITECTURE.md](ARCHITECTURE.md)** — Full technical stack, dependency choices, and why we chose `pugixml` + `Clipper2` over NanoSVG / GEOS.
- **[ROADMAP.md](ROADMAP.md)** — Scoped phases from an iPad-ready Ink/Stitch SVG→PES MVP to full parity and conversational Gemini editing.
- **[docs/GEMINI_COPILOT.md](docs/GEMINI_COPILOT.md)** — Headless `EmbroideryAPI` tool surface, undo transactions, and Gemini Function Calling + Vision architecture.
- **[docs/INKSTITCH_COMPAT.md](docs/INKSTITCH_COMPAT.md)** — Supported `inkstitch:*` attributes, satin rail/rung conventions, and millimeter unit rules.
- **[docs/BROTHER_PES_WORKFLOW.md](docs/BROTHER_PES_WORKFLOW.md)** — Brother `.pes`/`.pec` details, hoop sizes, and iPad-to-machine transfer flow.
- **[docs/PI_ZERO_WIFI_BRIDGE.md](docs/PI_ZERO_WIFI_BRIDGE.md)** — Raspberry Pi Zero 2 W Wi-Fi-to-USB bridge setup, 5V power-isolation safety guide, and [`pi-bridge/`](pi-bridge/) daemon API.

---

## License Note

Target license is **GNU General Public License v3.0 (GPLv3)** to align cleanly with **SolEngine** and **Ink/Stitch** (allowing direct algorithmic reference and compatibility with Ink/Stitch's open-source ecosystem).
