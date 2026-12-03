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

    // Ties / trims
    int ties = 0; // 0 = both, 1 = before, 2 = after, 3 = neither
    bool trim_after = false;
};

struct EmbroideryElement {
    std::string id;
    std::string layer_name;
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

    // Writes updated global/per-element inkstitch:* parameters back to the preserved pugixml DOM
    // without stripping any Inkscape metadata, guides, or layers.
    void sync_params_to_dom();
    std::string save_to_string() const;
    bool save_to_file(const std::string& path) const;

private:
    pugi::xml_document dom_;
};

} // namespace eatstitch
