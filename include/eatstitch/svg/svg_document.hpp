#pragma once

#include "eatstitch/stitch/stitch_plan.hpp"

#include <pugixml.hpp>

#include <cstdint>
#include <string>
#include <vector>

namespace eatstitch {

struct Vec2 {
    float x = 0.0f;
    float y = 0.0f;
};

struct Polyline {
    std::vector<Vec2> points;
    bool closed = false;
};

enum class ElementKind : uint8_t {
    Fill = 0,
    RunningStitch,
    SatinColumn
};

struct EmbroideryParams {
    // Fill parameters (Ink/Stitch defaults)
    float angle_deg = 0.0f;
    float row_spacing_mm = 0.25f;
    float max_stitch_length_mm = 3.0f;
    int stagger = 4;
    float expand_mm = 0.0f;
    bool fill_underlay = true;
    float fill_underlay_row_spacing_mm = 3.0f;
    float fill_underlay_inset_mm = 0.6f;
    float fill_underlay_max_stitch_length_mm = 3.0f;

    // Running stitch parameters
    float running_stitch_length_mm = 2.5f;
    int bean_stitch_repeats = 0;

    // Satin column parameters
    bool satin_column = false;
    float zigzag_spacing_mm = 0.4f;
    float pull_compensation_mm = 0.0f;
    bool center_walk_underlay = false;
    bool contour_underlay = false;
    bool zigzag_underlay = false;

    // Ties / trims / stops
    int ties = 0; // 0 = both, 1 = before, 2 = after, 3 = neither
    bool trim_after = false;
    bool stop_after = false;
};

struct EmbroideryElement {
    std::string id;
    std::string layer_name;
    std::string group_id;    // Outermost logical group ID (e.g. "font_geneva_simple_group")
    std::string group_label; // Human-readable group label (e.g. "Text: Hello!")
    pugi::xml_node xml_node; // Preserved DOM node for lossless round-trip save

    ElementKind kind = ElementKind::Fill;
    bool has_fill = false;
    bool has_stroke = false;
    bool fill_even_odd = false;
    ColorRGB fill_color{0, 0, 0};
    ColorRGB stroke_color{0, 0, 0};
    float stroke_width_mm = 0.0f;
    bool stroke_dashed = false;

    std::vector<Polyline> subpaths; // Already transformed into physical mm
    EmbroideryParams params;

    // Ink/Stitch attached command markers (via <use> + inkscape:connection-start/end)
    bool has_fill_start = false;
    Vec2 fill_start_mm{};
    bool has_fill_end = false;
    Vec2 fill_end_mm{};
    bool ignored_by_command = false;

    // Affine transforms [a, b, c, d, e, f] captured during DOM walk for exact mm-space edits
    float parent_xform[6] = {1.0f, 0.0f, 0.0f, 1.0f, 0.0f, 0.0f};
    float local_xform[6] = {1.0f, 0.0f, 0.0f, 1.0f, 0.0f, 0.0f};
};

struct SvgLoadResult {
    bool ok = false;
    std::string error;
};

class SvgDocument {
public:
    std::string name = "Untitled";
    float width_mm = 100.0f;
    float height_mm = 100.0f;
    std::vector<EmbroideryElement> elements;

    SvgLoadResult load_from_memory(const char* xml_data, size_t size);
    SvgLoadResult load_from_file(const std::string& path);

    // Initializes a clean blank Ink/Stitch-compatible SVG canvas (in mm) for creating designs from scratch.
    void init_blank(float w_mm = 100.0f, float h_mm = 100.0f, const std::string& doc_name = "Untitled");

    // Initializes a multi-color Ink/Stitch-compatible demo badge SVG (navy circle, gold star, white ring)
    // so the app starts with a fully editable vector embroidery document.
    void init_demo_design();

    // Re-extracts `elements` from the current in-memory pugixml DOM.
    void rebuild_elements_from_dom();

    // Geometry mutations in physical millimeters (preserving Inkscape layers & inkstitch:* metadata):
    bool add_path_mm(const std::string& desired_id,
                     const std::string& svg_d_mm,
                     ElementKind kind,
                     ColorRGB color,
                     const EmbroideryParams& params,
                     std::string& out_id);
    // Appends a <g> group whose local coordinate space is physical millimeters (mm).
    pugi::xml_node append_mm_group(const std::string& desired_id, const std::string& label);
    bool replace_element_path_mm(const std::string& id, const std::string& svg_d_mm);
    size_t delete_elements_by_ids(const std::vector<std::string>& ids);
    size_t transform_elements_mm(const std::vector<std::string>& ids,
                                 float dx_mm,
                                 float dy_mm,
                                 float scale_x,
                                 float scale_y,
                                 float rotate_deg);

    // Writes updated global/per-element inkstitch:* parameters back to the preserved pugixml DOM
    // without stripping any Inkscape metadata, guides, or layers.
    void sync_params_to_dom();
    std::string save_to_string() const;
    bool save_to_file(const std::string& path) const;

private:
    pugi::xml_document dom_;
    float root_xform_[6] = {1.0f, 0.0f, 0.0f, 1.0f, 0.0f, 0.0f};
};

} // namespace eatstitch
