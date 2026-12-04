# Eatstitch Gemini Copilot & Headless Embroidery API

Eatstitch is designed as a **chat-first embroidery studio**: instead of building a heavy Inkscape-style vector editor or embedding a scripting VM, users interact with a **clean visual canvas + chat drawer** backed by Google's **Gemini API (Function Calling + Vision)** and a lean, headless C++ **Embroidery Command & Query API**.

---

## 1. Architecture Overview

```text
  [ Touch Canvas & Quick Inspector ]       [ Gemini Chat Drawer (BYOK) ]
                 │                                      │
                 │  (direct tweaks)                     │  prompt + optional canvas PNG
                 │                                      ▼
                 │                         ┌───────────────────────────┐
                 │                         │   Gemini API (REST/JSON)  │
                 │                         │  • Native Function Calling│
                 │                         │  • Multimodal Vision      │
                 │                         └────────────┬──────────────┘
                 │                                      │  functionCall[] / functionResponse[]
                 ▼                                      ▼
  ┌────────────────────────────────────────────────────────────────────────┐
  │          Headless EmbroideryAPI (include/eatstitch/api/)               │
  │  • Single undoable transaction per AI turn (pugixml DOM snapshot)      │
  │  • JSON-serializable Query, Mutate, Geometry, and Creation commands    │
  │  • Preserves all inkstitch:* & inkscape:* XML attributes losslessly    │
  └────────────────────────────────────────────────────────────────────────┘
                                       │
                                       ▼
           SVG DOM (pugixml) → Clipper2 → StitchEngine → StitchPlan
                                                              │
                                        ┌─────────────────────┴──────────────┐
                                        ▼                                    ▼
                              3D Stitch Preview                    Machine Export (.pes/.dst)
                             (WebGPU / WebGL2)                     + Diagnostic Stats to AI
```

### Why Function Calling + Headless API (and no Eatscript VM)?
- **Leaner WASM & native binaries:** Avoids shipping a lexer, parser, bytecode VM, and stdlib—staying comfortably inside the `< 2 MB` gzipped iPad WebGL2 budget.
- **Higher LLM reliability:** Gemini's schema-enforced `functionDeclarations` constrain tool names and argument types at the API level, eliminating custom-DSL syntax hallucinations.
- **Native read → reason → mutate → verify loop:** Embroidery editing requires inspecting element IDs, mm bounds, stitch/jump counts, and hoop fit before and after making edits.
- **Vision-assisted editing:** Attaching a downscaled PNG snapshot of the 3D stitch canvas lets Gemini visually inspect overlap, proportions, and stitch direction alongside exact JSON metrics.

---

## 2. Conversational Turn Lifecycle

1. **Context Assembly:** When the user sends a message (e.g., *"Add a 3 mm Brother Red satin border around the heart and fit everything in a 4×4 hoop"*), Eatstitch attaches:
   - Recent chat history
   - Compact `DocumentSummary` JSON (hoop size, element list with IDs/types/bounds/colors, stitch/jump/trim totals)
   - Optional downscaled canvas PNG snapshot (when visual layout matters)
   - Tool schema (`functionDeclarations`) generated directly from the `EmbroideryAPI` registry
2. **Tool Execution in a Transaction:**
   - Read-only queries (`get_element_details`, `diagnose_design`) execute immediately with no document mutation.
   - Mutating calls open a single `UndoTransaction` for the turn (snapshotting the `pugixml` DOM once).
   - After mutations apply, `StitchEngine` recalculates the `StitchPlan` (`< 30 ms`), and each `functionResponse` returns updated stitch stats and any warnings (e.g., `hoop_overflow`, `satin_too_narrow`, `high_jump_count`).
3. **Self-Correction & Confirmation:**
   - If a warning is returned (for example, scaling caused a satin column to drop below `1.0 mm`), Gemini sees it immediately and can either adjust or explain the trade-off to the user.
   - The 3D stitch preview updates live on canvas, and a single **Undo** reverts the entire AI turn.

---

## 3. Headless `EmbroideryAPI` Tool Surface

All coordinates are in **millimeters (mm)**; all mutations preserve `inkstitch:*` and `inkscape:*` attributes in the underlying `pugixml` DOM.

### A. Inspection & Diagnostics (Read-Only)
| Tool | Purpose |
| :--- | :--- |
| `get_document_summary()` | Returns hoop dimensions, layer/element hierarchy (IDs, labels, stitch types, colors, mm bounding boxes), and overall stitch/jump/trim/color-change counts. |
| `get_element_details(id)` | Returns full `inkstitch:*` parameter map, path/rail summary, bounds, and per-element stitch count. |
| `diagnose_design()` | Checks for hoop overflow, excessive jump stitches, narrow (`< 1.0 mm`) or overly wide (`> 7.0 mm`) satins, tiny fragments, and high stitch-density pileups. |

### B. Stitch Parameters & Thread Styling
| Tool | Purpose |
| :--- | :--- |
| `set_stitch_params(ids[], params)` | Updates `inkstitch:*` attributes (`row_spacing_mm`, `angle`, `running_stitch_length_mm`, `pull_compensation_mm`, `underlay`, `zig_zag_spacing_mm`, `stagger`, etc.). |
| `set_thread_color(ids[], color)` | Sets thread color by hex (`#CC0000`) or palette name/code (e.g., `"Brother 800 Red"`), snapping to the active machine palette when requested. |
| `set_stitch_type(ids[], type)` | Switches elements between `fill`, `satin`, `running`, `bean`, or `ignore`. |
| `reorder_elements(ordered_ids[])` | Changes stitch-out sequence / color-block ordering. |
| `optimize_stitch_order(keep_color_blocks)` | Reorders elements to minimize jump stitches and trims. |

### C. Layout & Geometry (`Clipper2` + SVG Transforms)
| Tool | Purpose |
| :--- | :--- |
| `transform_elements(ids[], translate_mm, scale, rotate_deg, preserve_density)` | Moves, scales, or rotates elements in mm while keeping stitch density physically consistent. |
| `fit_to_hoop(hoop_preset, margin_mm)` | Centers and optionally scales the design to fit cleanly within a Brother hoop (`100x100`, `130x180`, `160x260`, etc.). |
| `boolean_op(target_id, clip_id, op)` | Performs `union`, `difference`, `intersection`, or `xor` via `Clipper2` (e.g., removing hidden fill underneath overlapping shapes). |
| `offset_element(id, distance_mm, stitch_type, color)` | Creates an inset or outset path/border around an existing element via `Clipper2`. |
| `duplicate_pattern(id, mode, count, params)` | Generates `linear`, `grid`, or `radial` copies (covers repeating borders, petals, and motifs cleanly without a scripting VM). |

### D. Creation & Digitizing Primitives
| Tool | Purpose |
| :--- | :--- |
| `add_shape(shape, params, stitch_type, color)` | Creates `rect`, `rounded_rect`, `circle`, `ellipse`, `star`, or `polygon` in mm. |
| `add_path(svg_d, stitch_type, params, color)` | Adds an SVG path (`M/L/C/Q/A/Z`) in mm with initial `inkstitch:*` params. |
| `add_satin_column(rail1_d, rail2_d, rungs[], params, color)` | Creates a valid Ink/Stitch dual-rail + rungs satin column. |
| `add_border(target_ids[], style, width_mm, offset_mm, color)` | Adds a `satin`, `running`, `triple`, or `scalloped` border around selected elements or the full design. |
| `add_text(text, font_id, height_mm, position_mm, arc_radius_mm, color)` | Places pre-digitized satin/running lettering *(Phase 2)*. |
| `add_command(target_id, command, position_mm)` | Attaches Ink/Stitch `<use>` commands (`fill_start`, `fill_end`, `trim`, `stop`). |
| `delete_elements(ids[])` | Removes elements cleanly from the SVG DOM. |

### E. Document & Session
| Tool | Purpose |
| :--- | :--- |
| `set_hoop(preset_or_mm)` | Sets the active machine hoop overlay and bounds check. |
| `undo()` / `redo()` | Reverts or reapplies the last transaction. |

---

## 4. Platform Transport & Footprint Notes

- **Bring Your Own Key (BYOK):** API key is stored locally (`localStorage` on web/iPad, user config file or `GEMINI_API_KEY` env var on desktop), with an optional custom endpoint URL for users who prefer a proxy.
- **Non-blocking Async HTTP:**
  - **Web / iPad Safari (WebGL2 WASM):** Uses a tiny async JS `fetch()` bridge (`EM_JS` / `emscripten_fetch`)—single-threaded, zero `SharedArrayBuffer`, never stalls the 60 FPS render loop.
  - **Desktop (Windows / macOS / Linux):** Native async HTTP (`WinHttp` on Windows) on a background worker posting results into a main-thread queue.
- **Minimal Dependencies:** Uses a small zero-dependency JSON parser/serializer (~400 lines, mirroring Eatsbits' `json_parser.hpp`) with no external HTTP or LLM SDK libraries.
- **Safety Guardrail:** Gemini never writes raw XML strings directly; every edit passes through typed `EmbroideryAPI` operations so `inkstitch:*` metadata and `.svg` round-tripping remain intact.
