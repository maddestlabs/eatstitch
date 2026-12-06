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

- [x] **SVG Loader (`pugixml`):** Parse Inkscape layers, `<path>` / basic shapes, transforms, `mm` units, `stroke-dasharray`, and core `inkstitch:*` attributes.
- [x] **Core Stitch Engines:**
  - [x] Running stitch & Bean/Triple stitch.
  - [x] Basic Satin Column (dual-rail interpolation + pull compensation; full rung-splitting & satin underlay tracked in Phase 2).
  - [x] Basic Tatami Fill (angled scanlines via `Clipper2`, stitch length, row spacing, stagger, contour + perpendicular underlay).
  - [x] Lock-in / lock-out stitches and jump/trim handling.
- [x] **Brother `.pes` / `.pec` Exporter & Reader:**
  - [x] Write valid `.pes` files with Brother thread palette mapping, PEC LCD thumbnails, and hoop bounds validation.
  - [x] Read existing `.pes` / `.pec` files for stitch inspection & simulation.
- [x] **3D Stitch Renderer & Simulator:**
  - [x] Instanced 3D-shaded thread rendering with fabric background and hoop overlay (WebGPU + standalone WebGL2).
  - [x] Play/pause/scrub stitch-out simulator with stitch count, color count, and physical dimensions readout.
- [x] **Headless `EmbroideryAPI` & Undo Transactions:**
  - [x] Core inspection & mutation commands (`get_document_summary`, `diagnose_design`, `set_stitch_params`, `set_thread_color`, `set_stitch_type`, `transform_elements`, `fit_to_hoop`, `reorder_elements`, `optimize_stitch_order`, `undo`/`redo`) backed by undoable `pugixml` DOM snapshots.
- [x] **Touch-First iPad UI & Gemini Chat MVP:**
  - [x] Open `.svg` / `.pes` from iPadOS Files; export `.pes` and round-trip `.svg` back to Files.
  - [x] Live parameter inspector (density, angle, stitch length, underlay) and interactive element reference list.
  - [x] Collapsible Gemini Copilot drawer (BYOK, async `fetch()` on Web/WebGL2, `WinHttp` on desktop) wired to `EmbroideryAPI` tools with per-turn rollback.

---

## Phase 2 — Ink/Stitch Parity Core & Pre-Digitized Font Library
*Goal: Match Ink/Stitch's signature stitch-quality algorithms on complex real-world designs and add crisp satin lettering alongside Nano Banana's stylized display text.*

- [ ] **Full Satin Column Engine (Rung-Aware):**
  - [x] Split dual rails at Ink/Stitch rung intersections so curves, corners, and serifs stitch cleanly perpendicular to every stroke.
  - [x] Closed-loop satin columns (e.g. `O`, `0`, rings) and `center_walk` / `contour` satin underlays.
  - [ ] Satin Auto-Route: automatic splitting and travel routing across connected satin columns.
- [ ] **Ink/Stitch Pre-Digitized Font Library & Live Visual Font Picker:**
  - [x] Parse Ink/Stitch font packages (`font.json` metadata + SVG glyph paths with `GlyphLayer-*`, kerning, `horiz_adv_x`, `min_scale`/`max_scale`).
  - [x] Curated starter bundle (6 official Ink/Stitch fonts: *Ink/Stitch Small Font*, *Geneva Simple Sans*, *Violin Serif*, *Learning curve*, *Emilio 20*, *Chicken Scratch*) lazy-loaded from `assets/fonts/`.
  - [x] Live visual **Font Studio** modal (`T`) where typing your actual phrase renders live previews in every font before inserting.
  - [ ] Circular arc / curved-path text layout + custom user font-pack upload.
  - [x] Hybrid text workflow: use Ink/Stitch satin fonts for crisp small/medium lettering (5–25 mm), and Nano Banana (`🎨`) for large graphical/stylized display typography (≥ 20 mm).
- [ ] **Graph-Based Auto-Fill:** Hole-aware underpath routing (Eulerian trail / shortest-path travel underneath future fill stitches) to eliminate unnecessary jumps and trims.
- [ ] **Ink/Stitch Commands:** Parse `<use>` + `inkscape:connection-start/end` for `fill_start`, `fill_end`, `trim`, `stop`, and `ignore_object`.
- [ ] **Thread Palettes:** Full Madeira Polyneon/Rayon and DMC color charts alongside Brother, with perceptual nearest-color matching.
- [ ] **Additional Formats:** `.dst`, `.jef`, `.exp`, `.vp3`.

---

## Phase 3 — Conversational Design Creation, Nano Banana Art & Focused Touch Editing
*Goal: Empower creating and modifying designs directly on iPad by chatting with Gemini—backed by Nano Banana visual concept generation, raster-to-stitch tracing, and minimal direct-manipulation tools.*

- [x] **Full Gemini Copilot Toolset & Vision Feedback:**
  - [x] Geometry & creation tools (`add_shape`, `add_path`, `add_border`, `boolean_op`, `offset_element`, `add_text`, `replace_element_path`, `delete_elements`).
  - [x] Multimodal canvas PNG snapshots (`👁` Vision toggle) and cropped region highlights attached to chat turns.
  - [x] Prompt templates / quick action chips (*Diagnose*, *Fit & Optimize*, *Satin Border*, *Denser Fill*).
- [x] **Nano Banana Visual Art & Stylized Text Pipeline:**
  - [x] `generate_concept_art` tool with always-on bold flat-color embroidery patch guardrails and smart routing for illustrations & stylized typography.
  - [x] One-shot `🎨` Force Nano Banana composer pill (auto-resets after send) with automatic reference/canvas context.
  - [x] Fast C++/WASM quantized-color **Raster Auto-Tracer** (`Clipper2` overlap subtraction, Brother palette snapping, speckle filtering) with **Trace to Stitches**, **Append to Design**, and **Trace + AI Digitize** actions.
- [ ] **Focused Direct-Manipulation Touch Tools:**
  - [x] Tap-to-select elements, jump stitches, or drag-box regions (`🎯`) to attach directly into Gemini chat.
  - [ ] On-canvas move/scale/rotate handles with automatic stitch density preservation, plus optional Apple Pencil satin rung/node nudge.
  - [ ] Color-block sequence drag-to-reorder in the Inspector panel.
