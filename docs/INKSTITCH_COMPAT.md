# Ink/Stitch SVG Compatibility Specification

Eatstitch treats Ink/Stitch's SVG schema as a **first-class native format** so users can open existing Ink/Stitch designs accurately and round-trip edits without losing Inkscape metadata.

---

## 1. Document Units & Coordinate System

Embroidery machines operate in physical millimeters (`0.1 mm` per stitch step in `.pes` / `.dst`).

- **Inkscape DPI:** `96.0 px = 25.4 mm` (`1 mm = 3.7795275590551185 px`).
- **Physical Scaling:** Always compute the SVG-user-unit-to-millimeter scale factor from the root `<svg>` element's physical `width`/`height` (`mm`, `cm`, `in`, `pt`, `pc`, `px`) divided by `viewBox` width/height.
- **Coordinate Precision:** Convert all path coordinates through their full ancestor `<g transform="...">` chain into physical `mm` before passing to `Clipper2` or stitch generators.

---

## 2. DOM & Layer Preservation Rules (`pugixml`)

- Never flatten the XML tree on load. Maintain a mapping between runtime `EmbroideryElement`s and their underlying `pugi::xml_node`.
- Preserve all unknown namespaces and attributes (`inkscape:*`, `sodipodi:*`, `xmlns:*`, `id`, `inkscape:label`, `inkscape:groupmode="layer"`).
- Respect visibility: skip elements or ancestor groups with `display: none` or `visibility: hidden` (and groups marked with `inkstitch:ignore_layer` / `ignore_object`).
- Stitch order defaults to SVG **document order** (bottom-to-top in Inkscape's Layers/Objects panel), respecting explicit `inkstitch:stacking_order` if present.

---

## 3. Path Conventions & Element Classification

Ink/Stitch classifies an SVG `<path>` (or converted basic shape) based on its fill, stroke, and `inkstitch:*` attributes:

| Ink/Stitch Type | Detection Rule |
| :--- | :--- |
| **Satin Column** | `inkstitch:satin_column="true"` (or `"1"`). Subpaths in `d="..."` consist of 2 rails (longest open/closed paths) + 0 or more short crossing **rungs** that define stitch direction. |
| **Running / Bean / Ripple Stitch** | Has visible `stroke` (not `none`), and either has `stroke-dasharray` set OR `inkstitch:running_stitch_length_mm` / `inkstitch:bean_stitch_repeats` / `inkstitch:stroke_method` set. |
| **Zigzag / Simple Satin Stroke** | Has visible solid `stroke` (no `stroke-dasharray`) and `stroke-width` > threshold (when not explicitly set to running stitch). |
| **Fill (Auto-Fill / Tatami / Contour)** | Has visible `fill` (not `none`). Multiple subpaths represent outer boundaries and holes (`fill-rule: evenodd` or `nonzero`). |

*(Note: A single SVG `<path>` can have BOTH a visible fill and a visible stroke—Ink/Stitch stitches the fill first, then the stroke.)*

---

## 4. Priority `inkstitch:*` Attributes to Support

### Fill Attributes
- `inkstitch:fill_method` (`auto_fill`, `legacy_fill`, `contour_fill`, `guided_fill`, `meander_fill`, `circular_fill`)
- `inkstitch:angle` (fill angle in degrees)
- `inkstitch:row_spacing_mm` (distance between fill rows, default `~0.25 mm`)
- `inkstitch:max_stitch_length_mm` (tatami stitch length, default `~3.0 mm`)
- `inkstitch:stagger` (row stagger divisor, default `4`)
- `inkstitch:running_stitch_length_mm` (underpath / travel stitch length)
- `inkstitch:fill_underlay` (`true` / `false`)
- `inkstitch:fill_underlay_angle`, `inkstitch:fill_underlay_row_spacing_mm`, `inkstitch:fill_underlay_inset_mm`, `inkstitch:fill_underlay_max_stitch_length_mm`
- `inkstitch:expand_mm` (pull compensation expansion)
- `inkstitch:underpath` (`true` / `false`)
- `inkstitch:skip_last` (`true` / `false`)

### Satin Column Attributes
- `inkstitch:satin_column` (`true` / `false`)
- `inkstitch:zigzag_spacing_mm` (peak-to-peak spacing, default `~0.4 mm`)
- `inkstitch:pull_compensation_mm` & `inkstitch:pull_compensation_percent`
- `inkstitch:contour_underlay`, `inkstitch:contour_underlay_inset_mm`, `inkstitch:contour_underlay_stitch_length_mm`
- `inkstitch:center_walk_underlay`, `inkstitch:center_walk_underlay_stitch_length_mm`, `inkstitch:center_walk_underlay_repeats`
- `inkstitch:zigzag_underlay`, `inkstitch:zigzag_underlay_spacing_mm`, `inkstitch:zigzag_underlay_inset_mm`
- `inkstitch:short_stitch_inset`, `inkstitch:short_stitch_distance_mm`
- `inkstitch:e_stitch` (`true` / `false`)
- `inkstitch:random_width_increase_percent`, `inkstitch:random_width_decrease_percent`
- `inkstitch:split_method`, `inkstitch:split_length_mm`

### Stroke / Running Stitch Attributes
- `inkstitch:stroke_method` (`running_stitch`, `ripple_stitch`, `zigzag_stitch`, `manual_stitch`)
- `inkstitch:running_stitch_length_mm`
- `inkstitch:running_stitch_tolerance_mm`
- `inkstitch:repeats`
- `inkstitch:bean_stitch_repeats` (e.g., `"1"` for triple stitch)

### Global / Command Attributes
- `inkstitch:trim_after` (`true` / `false`)
- `inkstitch:stop_after` (`true` / `false`)
- `inkstitch:ties` (`0` = both, `1` = before, `2` = after, `3` = neither)
- `inkstitch:lock_start` / `inkstitch:lock_end`
- Ink/Stitch Visual Commands: `<use xlink:href="#inkstitch_trim">` (and `stop`, `fill_start`, `fill_end`, `satin_cut_point`, `ignore_object`) linked via `<path inkscape:connection-start="#..." inkscape:connection-end="#...">`.

---

## 5. Round-Trip Save Contract

When the user edits a parameter in Eatstitch and saves `.svg`:
1. Modify only the targeted `inkstitch:*` attribute (or `style` / `transform`) on the existing `pugi::xml_node`.
2. Ensure the root `<svg>` declares `xmlns:inkstitch="http://inkstitch.org/namespace"`.
3. Leave all unrelated Inkscape metadata, guides, grids, and comments untouched.
