# Eatstitch Development Roadmap

This roadmap is scoped to deliver a **genuinely useful iPad + Brother machine app quickly**, without getting bogged down trying to build a full Inkscape clone.

---

## Phase 0 — Repository & Core Skeleton
- [x] Establish repo structure and architectural documentation.
- [x] Set up CMake + Emscripten build scripts mirroring SolEngine (`build.ps1`, `build-web.ps1`, `build-webgl.ps1` for Safari 15.2+ / iPadOS).
- [x] Vendor lightweight dependencies in `third_party/`: `pugixml` and `Clipper2`.
- [x] Port minimal SolEngine WebGPU + standalone WebGL2 canvas shell and touch pan/zoom camera.
- [x] Collect a small `samples/` suite of real Ink/Stitch `.svg` files and their known-good `.pes` exports for visual/stitch-count comparison.

---

## Phase 1 — iPad Ink/Stitch Viewer, Param Editor & Brother `.pes` MVP
*Goal: Immediately replace the slow laptop for opening existing Ink/Stitch SVGs, tweaking stitch settings live, previewing, and exporting `.pes` to a Brother machine.*

- [ ] **SVG Loader (`pugixml`):** Parse Inkscape layers, `<path>` / basic shapes, transforms, `mm` units, `stroke-dasharray`, and core `inkstitch:*` attributes.
- [ ] **Core Stitch Engines:**
  - [ ] Running stitch & Bean/Triple stitch.
  - [ ] Satin Column (dual-rail + rungs, basic center-walk/zig-zag/contour underlay, pull compensation).
  - [ ] Basic Tatami Fill (angled scanlines via `Clipper2`, stitch length, row spacing, stagger, contour underlay).
  - [ ] Lock-in / lock-out stitches and jump/trim handling.
- [ ] **Brother `.pes` / `.pec` Exporter & Reader:**
  - [ ] Write valid `.pes` files with Brother thread palette mapping and hoop bounds validation.
  - [ ] Read existing `.pes` / `.dst` files for stitch inspection & simulation.
- [ ] **3D Stitch Renderer & Simulator:**
  - [ ] Instanced 3D-shaded thread rendering with fabric background and hoop overlay.
  - [ ] Play/pause/scrub stitch-out simulator with stitch count, color count, and physical dimensions readout.
- [ ] **Headless `EmbroideryAPI` & Undo Transactions:**
  - [ ] Core inspection & mutation commands (`get_document_summary`, `diagnose_design`, `set_stitch_params`, `set_thread_color`, `transform_elements`, `fit_to_hoop`, `reorder_elements`) backed by undoable `pugixml` DOM snapshots.
- [ ] **Touch-First iPad UI & Gemini Chat MVP:**
  - [ ] Open `.svg` / `.pes` from iPadOS Files; export `.pes` and round-trip `.svg` back to Files.
  - [ ] Live parameter inspector (density, angle, underlay, pull comp, scale) and color-block sequence reordering.
  - [ ] Collapsible Gemini Chat drawer (BYOK, async `fetch()` on WebGL2 / `WinHttp` on desktop) wired to Phase 1 `EmbroideryAPI` tools for natural-language tweaking and diagnostics.

---

## Phase 2 — Ink/Stitch Parity Core
*Goal: Match Ink/Stitch's signature stitch-quality algorithms on complex real-world designs.*

- [ ] **Graph-Based Auto-Fill:** Hole-aware underpath routing (Eulerian trail / shortest-path travel underneath future fill stitches) to eliminate unnecessary jumps and trims.
- [ ] **Satin Auto-Route:** Automatic splitting and travel routing across connected satin columns.
- [ ] **Ink/Stitch Commands:** Parse `<use>` + `inkscape:connection-start/end` for `fill_start`, `fill_end`, `trim`, `stop`, and `ignore_object`.
- [ ] **Thread Palettes:** Full Brother, Madeira Polyneon/Rayon, and DMC color charts with perceptual nearest-color matching.
- [ ] **Pre-Digitized Lettering:** Support Ink/Stitch-compatible satin/running embroidery font packages (JSON/SVG glyph definitions) with arc/baseline text layout.
- [ ] **Additional Formats:** `.dst`, `.jef`, `.exp`, `.vp3`.

---

## Phase 3 — Conversational Design Creation & Focused Touch Editing
*Goal: Empower creating and modifying designs directly on iPad by chatting with Gemini—backed by lightweight visual confirmation and minimal direct-manipulation tools, without needing desktop Inkscape.*

- [ ] **Full Gemini Copilot Toolset & Vision Feedback:**
  - [ ] Geometry & creation tools (`add_shape`, `add_path`, `add_satin_column`, `add_border`, `boolean_op`, `offset_element`, `duplicate_pattern`, `add_text`, `add_command`).
  - [ ] Multimodal canvas PNG snapshots attached to chat turns so Gemini can visually inspect stitch-out results and self-correct warnings.
  - [ ] Prompt templates / quick actions (e.g., *"Fix jump stitches"*, *"Fit to 4×4 hoop"*, *"Add satin border"*).
- [ ] **Minimal Direct-Manipulation Touch Tools:**
  - [ ] Tap-to-select elements/color blocks (passing selection context directly into Gemini chat).
  - [ ] Move/scale/rotate handles with automatic stitch density preservation, plus optional Apple Pencil satin rung/node nudge.
- [ ] **Optional Raster Auto-Trace:** Lightweight Potrace-style black-and-white / quantized-color bitmap tracing to SVG paths (triggerable from chat or import).
